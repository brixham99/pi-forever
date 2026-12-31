import sys; sys.set_int_max_str_digits(0)
import sys, os
# Reference pi digits by Machin's formula in exact integer arithmetic: pi = 4*(4*atan(1/5) - atan(1/239))
N = int(sys.argv[2]) if len(sys.argv) > 2 else 100000
G = 20
S = 10 ** (N + G)
def atan_inv(x):
    x2 = x * x; t = S // x; s = t; n = 1; sign = -1
    while t:
        t //= x2; s += sign * (t // (2*n+1)); sign = -sign; n += 1
    return s
ref = str(4 * (4 * atan_inv(5) - atan_inv(239)))[:N + 1]
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pi_ref_%dk.txt' % (N // 1000)), 'w').write(ref)
a = open(sys.argv[1]).read().strip().replace('.', '')
m = min(len(a), N)
bad = next((i for i in range(m) if a[i] != ref[i]), -1)
print('checked', m, 'digits;', 'all match' if bad < 0 else 'MISMATCH at digit %d: got %s want %s' % (bad+1, a[bad-5:bad+5], ref[bad-5:bad+5]))
