#pragma once

#include <cstddef>

// ============================================================================
// x86 thiscall 适配
//
// x86 下 C++ 非静态成员函数使用 __thiscall：this 走 ECX，其余参数走栈；
// 静态函数使用 __cdecl。MSVC 不允许对"自由函数/自由函数指针"施加 __thiscall
// （C3865），所以不能用 typedef void (__thiscall*)(void* pThis, ...) 的方式
// 描述被 Hook 的 Qt 成员函数——那样 x86 下参数会整体错位、栈损坏、进程崩溃。
//
// 正确做法（本头文件支持）：
//   1) 被 Hook 成员函数用"成员函数指针"描述 → 编译器生成 thiscall 调用；
//   2) detour 函数写成某个类的"成员函数"，其隐式 this 恰好接收 ECX 中的
//      目标对象指针；调用 Original 时用 (this->*Original)(args)。
//
// 静态函数（如 QFileDialog::getOpenFileName，导出名编码 SA）保持普通函数指针。
// x64 只有一种调用约定，本方案同样适用。
// ============================================================================

// 在对象指针、函数指针、成员函数指针之间按位转换地址。
// MSVC 中单继承类的成员函数指针与普通指针等宽（x86=4 字节，x64=8 字节）。
template <typename To, typename From>
inline To L10nBitCast(From from) {
    static_assert(sizeof(To) == sizeof(From), "L10nBitCast: size mismatch");
    union { From in; To out; } u;
    u.in = from;
    return u.out;
}
