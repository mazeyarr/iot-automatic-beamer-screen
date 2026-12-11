#!/usr/bin/env python3
"""Generate a local AES key from a passphrase; do not print or commit it."""
import getpass, hashlib, pathlib, sys
p = getpass.getpass('Nieuw wachtwoord (minimaal 16 tekens): ')
if len(p) < 16 or p != getpass.getpass('Herhaal wachtwoord: '):
    sys.exit('Wachtwoord is te kort of komt niet overeen.')
key = hashlib.pbkdf2_hmac('sha256', p.encode('utf-8'), b'bioscoopscherm-mazeyar-v1', 310000, 16)
path = pathlib.Path(__file__).resolve().parents[1] / 'mazeyar_iot_beamer_screen' / 'secret.h'
path.write_text('#pragma once\n#define SECRET_CONFIGURED 1\nconst uint8_t SECRET_KEY[16] = {' + ','.join('0x%02x' % b for b in key) + '};\n')
path.chmod(0o600)
print('Sleutel lokaal opgeslagen in secret.h. Upload de sketch opnieuw via USB.')
