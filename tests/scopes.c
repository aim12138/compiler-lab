int main() {
  int a = 1;
  {
    int a = 2;        // 遮蔽外层 a
    a = a + 1;        // 只改内层
    {
      const int a = 100;  // 再遮蔽一层，且为常量
      int b = a + 1;      // 101
      b = b - 1;
    }
  }
  {
    int c = 5;        // 兄弟块，与外层无关
    a = a + c;        // 1 + 5 = 6
  }
  return a;
}
