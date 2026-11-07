int main() {
  const int k = 3;
  int a = 1 + 2 * k;   // 7
  int b;               // 未初始化
  b = a - 4;           // 3
  a = a + b;           // 10
  return a % 5;        // 0
}
