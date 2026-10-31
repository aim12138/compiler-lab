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

## 支持的语法（Lv1–Lv3 范围）

```c
int main() {
  return 1 + 2 * 3 - -4;   // 表达式
}
```

- 函数：`int main()`（也接受 `int main(void)`）
- 语句：`return <表达式>;`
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

## 目录结构

```
Makefile          # 构建脚本（支持 BUILD_DIR 变量）
src/main.cpp      # 词法分析、语法分析、IR/汇编生成
tests/            # 本地测试用例
```
