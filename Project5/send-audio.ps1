# PC (Windows) playback audio -> ESP32 Wi-Fi speaker.
# Captures the default output device (WASAPI loopback) as 48000 Hz / 16bit / stereo and sends it over TCP.
# Usage: powershell -ExecutionPolicy Bypass -File send-audio.ps1 [-HostName 192.168.1.227] [-Port 5000]
# Stop with Ctrl+C. Restart the script after changing the default output device.
param(
  [string]$HostName = "192.168.1.227",
  [int]$Port = 5000
)

$source = @'
using System;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Threading;

public static class LoopbackSender
{
    [ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")]
    class MMDeviceEnumerator { }

    // Only the methods up to the last one used are declared (vtable order matters).
    [ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IMMDeviceEnumerator
    {
        void EnumAudioEndpoints(int dataFlow, int stateMask, out IntPtr devices);
        void GetDefaultAudioEndpoint(int dataFlow, int role, out IMMDevice device);
    }

    [ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IMMDevice
    {
        void Activate(ref Guid iid, int clsCtx, IntPtr activationParams, [MarshalAs(UnmanagedType.IUnknown)] out object obj);
    }

    [ComImport, Guid("1CB9AD4C-DBFA-4C32-B178-C2F568A703B2"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IAudioClient
    {
        void Initialize(int shareMode, uint streamFlags, long bufferDuration, long periodicity, ref WaveFormat format, IntPtr sessionGuid);
        void GetBufferSize(out uint frames);
        void GetStreamLatency(out long latency);
        void GetCurrentPadding(out uint padding);
        void IsFormatSupported(int shareMode, IntPtr format, out IntPtr closest);
        void GetMixFormat(out IntPtr format);
        void GetDevicePeriod(out long defaultPeriod, out long minPeriod);
        void Start();
        void Stop();
        void Reset();
        void SetEventHandle(IntPtr handle);
        void GetService(ref Guid iid, [MarshalAs(UnmanagedType.IUnknown)] out object service);
    }

    [ComImport, Guid("C8ADBD64-E71E-48A0-A4DE-185C395CD317"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IAudioCaptureClient
    {
        void GetBuffer(out IntPtr data, out uint frames, out uint flags, out ulong devicePosition, out ulong qpcPosition);
        void ReleaseBuffer(uint frames);
        void GetNextPacketSize(out uint frames);
    }

    [StructLayout(LayoutKind.Sequential, Pack = 2)]
    struct WaveFormat
    {
        public ushort FormatTag, Channels;
        public uint SamplesPerSec, AvgBytesPerSec;
        public ushort BlockAlign, BitsPerSample, ExtraSize;
    }

    const uint LOOPBACK = 0x00020000;
    const uint AUTOCONVERTPCM = 0x80000000;
    const uint SRC_DEFAULT_QUALITY = 0x08000000;
    const uint BUFFERFLAGS_SILENT = 0x2;

    public static void Run(string host, int port)
    {
        var enumerator = (IMMDeviceEnumerator)new MMDeviceEnumerator();
        IMMDevice device;
        enumerator.GetDefaultAudioEndpoint(0 /* render */, 0 /* console */, out device);

        var iidClient = typeof(IAudioClient).GUID;
        object obj;
        device.Activate(ref iidClient, 23 /* CLSCTX_ALL */, IntPtr.Zero, out obj);
        var client = (IAudioClient)obj;

        var format = new WaveFormat {
            FormatTag = 1, Channels = 2, SamplesPerSec = 48000, AvgBytesPerSec = 48000 * 4,
            BlockAlign = 4, BitsPerSample = 16, ExtraSize = 0
        };
        client.Initialize(0 /* shared */, LOOPBACK | AUTOCONVERTPCM | SRC_DEFAULT_QUALITY,
                          2000000 /* 200 ms */, 0, ref format, IntPtr.Zero);

        var iidCapture = typeof(IAudioCaptureClient).GUID;
        client.GetService(ref iidCapture, out obj);
        var capture = (IAudioCaptureClient)obj;

        using (var tcp = new TcpClient())
        {
            tcp.NoDelay = true;
            tcp.SendBufferSize = 16 * 1024;  // keep latency short
            tcp.SendTimeout = 5000;
            tcp.Connect(host, port);
            var stream = tcp.GetStream();
            Console.WriteLine("Connected to {0}:{1}. Sending PC audio (Ctrl+C to stop)", host, port);

            var buf = new byte[48000 * 4];
            client.Start();
            try
            {
                while (true)
                {
                    uint packet;
                    capture.GetNextPacketSize(out packet);
                    if (packet == 0) { Thread.Sleep(5); continue; }

                    IntPtr data;
                    uint frames, flags;
                    ulong pos, qpc;
                    capture.GetBuffer(out data, out frames, out flags, out pos, out qpc);
                    int bytes = (int)frames * 4;
                    if (bytes > buf.Length) buf = new byte[bytes];
                    if ((flags & BUFFERFLAGS_SILENT) != 0) Array.Clear(buf, 0, bytes);
                    else Marshal.Copy(data, buf, 0, bytes);
                    capture.ReleaseBuffer(frames);
                    stream.Write(buf, 0, bytes);
                }
            }
            finally { client.Stop(); }
        }
    }
}
'@

Add-Type -TypeDefinition $source

while ($true) {
  try {
    [LoopbackSender]::Run($HostName, $Port)
  } catch {
    Write-Host "Error: $($_.Exception.GetBaseException().Message)"
    Write-Host "Retrying in 3 seconds..."
    Start-Sleep -Seconds 3
  }
}
