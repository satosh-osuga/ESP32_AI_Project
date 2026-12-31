// Copyright (c) 2026 Satoshi.Osuga
// SPDX-License-Identifier: MIT
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <chrono>
struct Reg{const char*n;int*v;Reg*next;};
#define REGS static Reg*regs=nullptr;struct AddReg{Reg r;AddReg(const char*n,int*v){r={n,v,regs};regs=&r;}};
#define PARAM(name,def) static int name=def;static AddReg reg_##name(#name,&name)
#ifndef ADIR
#define ADIR ../../Project16
#endif
#ifndef BDIR
#define BDIR old
#endif
#define S2(x) #x
#define S(x) S2(x)
namespace A{ REGS
#include S(ADIR/Ai.h)
}
#undef SHOGI_H
#undef AI_H
#undef EVALTABLE_H
namespace B{ REGS
#include S(BDIR/Ai.h)
}
using Clock=std::chrono::steady_clock;
static Clock::time_point t0;static double limitMs;static uint32_t limitN;static bool byTime;
static double el(){return std::chrono::duration<double,std::milli>(Clock::now()-t0).count();}
