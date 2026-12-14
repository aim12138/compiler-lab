# SysY 编译器（Lv1：main 函数与目标代码生成）

北京大学《编译原理》实验 Lv1 实现：把 SysY 源程序翻译为 **Koopa IR** 或
**RISC-V 汇编**。

## 构建

```bash
make           # 生成 build/compiler（同时在仓库根目录放一份 ./compiler）
make clean
```

只需要 C++17 编译器，不依赖 Flex/Bison 或 libkoopa。

## 使用

```bash
./compiler -koopa input.c -o output.koopa   # SysY -> Koopa IR
./compiler -riscv input.c -o output.S       # SysY -> RISC-V 汇编
```

## 支持的语法（Lv1–Lv9 范围）

```c
int main() {
  const int k = 3;         // 常量定义（编译期求值）
  int a = 1 + 2 * k;       // 变量定义与初始化
  int b;                   // 未初始化变量
  b = a - 4;               // 赋值
  a = a + b;
  return a % 5;
}
```

- 函数：`int f(int a, int b)`、`void f(...)`、函数原型 `int f(int);`，支持递归与任意个数参数（RISC-V 下前 8 个走寄存器、其余走栈）
- 语句：`return <表达式>;`、赋值 `x = <表达式>;`、表达式语句、空语句 `;`、语句块 `{ ... }`
- 控制流（Lv6/Lv7）：`if (c) s [else s]`、`while (c) s`、`break;`、`continue;`
- 声明（Lv4）：`const int` 常量（编译期折叠）、`int` 变量，支持逗号分隔的多个定义符
- 数组（Lv9）：`int a[3]`、`int m[2][3]` 及更高维；局部/全局、`const` 数组；
  初始化列表按 clang/gcc 的 brace-elision 规则展开：无花括号标量扁平行优先填充，
  花括号列表初始化"从当前位置起、不超过本层成员大小的最大对齐子聚合"，不在子聚合
  边界上时按标量花括号处理；空 `{}` 占满一个成员步长，成员内多余元素截断；
  首维省略 `int a[][3]` 由初始化器消耗的元素数推断；
  数组作为函数参数退化为指针（`int a[]`、`int a[][3]`），支持 `getarray`/`putarray` 库函数
- 字面量：十进制、八进制（前导 `0`）、十六进制（`0x` / `0X`）
- 表达式（Lv3）：
  - 括号 `()`
  - 一元 `+` `-` `!`
  - 二元算术 `+` `-` `*` `/` `%`
  - 关系 `<` `>` `<=` `>=`，相等 `==` `!=`
  - 逻辑 `&&` `||`
  - 优先级由低到高：`||` → `&&` → `== !=` → `< > <= >=` → `+ -` → `* / %` → 一元 → 括号
- 注释：`// ...` 与 `/* ... */`
- 允许任意空白、缩进与 UTF-8 BOM

语义遵循 SysY/C：int32 二进制补码回绕，除法向零截断，取模结果与被除数同号，
关系与逻辑运算结果为 0 或 1。`&&` / `||` 在纯表达式上按逻辑与/或求值（无副作用，
结果与短路求值一致）。

变量落地：Koopa IR 用 `alloc`/`store`/`load`；RISC-V 用栈帧（`s0` 作帧基址），
帧大小按 16 字节对齐，函数出入口保存/恢复 `ra`、`s0`。

作用域（Lv5）：语句块 `{ ... }` 形成嵌套作用域，内层同名变量遮蔽外层（IR 中
自动改名 `@a` / `@a_1`，汇编中各自独立栈槽），块结束后内层名字不再可见；
常量同样参与遮蔽。

控制流（Lv6/Lv7）：Koopa IR 用基本块 + `br`/`jump` 实现，`alloc` 统一提升到
`%entry` 块；RISC-V 用标签 + `beqz`/`j` 实现，`break`/`continue` 通过循环上下文
栈解析到对应的结束块/条件块。

函数与全局变量（Lv8）：全局变量生成 `global @x = alloc i32, <init>`（RISC-V 落在
`.data` 段），函数按「被调用者在前」排序，库函数（`getint`/`putint`/`putch`/`getch`/
`starttime`/`stoptime`）按需生成 `decl`。注意 Koopa IR 禁止局部符号与全局符号同名，
因此局部 `alloc` 会围绕全局名自动换名（`@a` → `@a_1`）。`&&`/`||` 采用短路求值
（基本块 + 临时变量 / 标签跳转），保证带副作用的右操作数不会误执行。

## 输出示例

`tests/ret42.c`（`return 0x2A;`）的 Koopa IR：

```
fun @main(): i32 {
%entry:
  ret 42
}
```

RISC-V 汇编：

```asm
  .text
  .globl main
main:
  li a0, 42
  ret
```

## 评测结果

Lv1–Lv9 与 Final 在课程评测机（course.educg.net）上均为 **100.00**：Lv1–Lv9 各 35/35 AC，
Final 各 24/24 AC（Koopa IR 与 RISC-V 两个题目全部通过）。

## 目录结构

```
Makefile          # 构建脚本（支持 BUILD_DIR 变量）
src/main.cpp      # 词法分析、语法分析、IR/汇编生成
tests/            # 本地测试用例
```
