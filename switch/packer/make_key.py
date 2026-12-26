"""sig_key.h: a throwaway RSA key for the title's second signature, which the console checks against the npdm's copy."""
import sys
from cryptography.hazmat.primitives.asymmetric import rsa

k = rsa.generate_private_key(public_exponent=65537, key_size=2048).private_numbers()
with open(sys.argv[1], "w") as f:
    for name, v in (("nw_sig_n", k.public_numbers.n), ("nw_sig_d", k.d)):
        f.write(f"static const unsigned char {name}[256] = {{ {', '.join(map(str, v.to_bytes(256, 'big')))} }};\n")
