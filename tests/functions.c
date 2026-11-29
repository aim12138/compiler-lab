const int N = 3;
int a = 1;
int b = 2;

int gcd(int a, int b) {        // 参数与全局同名：IR 中必须换名
  while (b != 0) {
    int t = b;
    b = a % b;
    a = t;
  }
  a = a + 0;                   // 写全局同名参数不影响全局
  return a;
}

int many(int p0, int p1, int p2, int p3, int p4,
         int p5, int p6, int p7, int p8, int p9) {
  return p8 * 10 + p9;         // 第 9、10 个参数走栈
}

void show(int x) { putint(x); }

int main() {
  int g = gcd(12, 18);         // 6
  show(many(0, 1, 2, 3, 4, 5, 6, 7, 3, 7));  // 37
  return g + N;                // 9
}
