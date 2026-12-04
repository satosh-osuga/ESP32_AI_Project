// Arduino IDE でビルドするための定義（ESP-IDF の CMake が指定するものと同じ）。各 .c の先頭で読み込む。
#ifndef SMB2_ARDUINO_H
#define SMB2_ARDUINO_H
#define HAVE_CONFIG_H 1
#define NEED_READV 1
#define NEED_WRITEV 1
#define NEED_GETLOGIN_R 1
#define _U_ __attribute__((unused))
#endif
