#pragma once

// 进程内VEH抓AV栈，独立翻译单元——
// windows.h绝对不进main.cpp
// 的float成员与cereal serialize全线误编译，教训=带windows.h的工具代码一律独立.cpp）。
// debug构建有PDB=直接出函数名+偏移；stderr默认无缓冲，崩溃现场必落盘。
void RegisterToyCrashHandler();
