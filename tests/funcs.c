const int N = 3;
int g = 5;

int add(int a, int b) {
  return a + b;
}

int sum(int n) {
  int s = 0;
  int i = 0;
  while (i <= n) {
    s = s + i;
    i = i + 1;
  }
  return s;
}

void bump(int d) {
  g = g + d;
}

int main() {
  int r = add(sum(N), g);   // 6 + 5
  bump(r);                  // g = 16
  return g;
}
