"""Turn the vendored NIST CAVP and Wycheproof files into one line per
case for test_tls_vectors. Reads only files in this repository."""
import hashlib
import json
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent / 'vectors'
HASHES = {'SHA-256': 32, 'SHA-384': 48, 'SHA-512': 64}


def records(path):
    """Yield (brackets, fields) for each blank-line separated record."""
    brackets, fields = {}, {}
    for line in path.read_text().splitlines() + ['']:
        line = line.strip()
        if line.startswith('#'):
            continue
        if line.startswith('['):
            if fields:
                yield brackets, fields
                fields = {}
            inner = line[1:-1]
            if '=' in inner:
                key, value = inner.split('=', 1)
                brackets[key.strip()] = value.strip()
            else:
                brackets = {'name': inner}
        elif '=' in line:
            key, value = line.split('=', 1)
            fields[key.strip()] = value.strip()
        elif line == 'FAIL':
            fields['FAIL'] = ''
        elif not line and fields:
            yield brackets, fields
            fields = {}


def emit(*parts):
    print(' '.join(str(p) if p != '' else '-' for p in parts))


def sha():
    for size in (48, 64):
        bits = size * 8
        for _, f in records(ROOT / f'cavp/SHA{bits}ShortMsg.rsp'):
            if 'Len' in f:
                n = int(f['Len']) // 8
                emit('sha', size, f['Msg'][:2 * n], f['MD'])
        seed = None
        for _, f in records(ROOT / f'cavp/SHA{bits}Monte.rsp'):
            if 'Seed' in f:
                seed = f['Seed']
            if 'MD' in f:
                emit('monte', size, seed, f['MD'])
                seed = f['MD']


def gcm():
    for size in ('128', '256'):
        for _, f in records(ROOT / f'cavp/gcmEncryptExtIV{size}.rsp'):
            emit('gcm', f['Key'], f['IV'], f['PT'], f['AAD'], f['CT'], f['Tag'], 1)
        for _, f in records(ROOT / f'cavp/gcmDecrypt{size}.rsp'):
            valid = 'FAIL' not in f
            emit('gcm', f['Key'], f['IV'], f.get('PT', ''), f['AAD'], f['CT'], f['Tag'], int(valid))
    data = json.loads((ROOT / 'wycheproof/aes_gcm_test.json').read_text())
    for group in data['testGroups']:
        if group['ivSize'] != 96 or group['tagSize'] != 128 or group['keySize'] not in (128, 256):
            continue
        for t in group['tests']:
            emit('gcm', t['key'], t['iv'], t['msg'], t['aad'], t['ct'], t['tag'], int(t['result'] == 'valid'))


def ecdsa():
    for brackets, f in records(ROOT / 'cavp/SigVer.rsp'):
        curve, hash_name = brackets['name'].split(',')
        size = 32 if curve == 'P-256' else 48
        digest = hashlib.new(hash_name.replace('-', '').lower(), bytes.fromhex(f['Msg'])).hexdigest()
        point = '04' + f['Qx'].rjust(2 * size, '0') + f['Qy'].rjust(2 * size, '0')
        emit('ecdsa', size, point, digest, f['R'].rjust(2 * size, '0'), f['S'].rjust(2 * size, '0'),
             int(f['Result'].startswith('P')))
    for name, size in (('secp256r1_sha256', 32), ('secp384r1_sha384', 48)):
        data = json.loads((ROOT / f'wycheproof/ecdsa_{name}_p1363_test.json').read_text())
        for group in data['testGroups']:
            point = group['publicKey']['uncompressed']
            hash_name = group['sha'].replace('-', '').lower()
            for t in group['tests']:
                sig = t['sig']
                if len(sig) != 4 * size:
                    emit('ecdsa', size, point, hashlib.new(hash_name, bytes.fromhex(t['msg'])).hexdigest(),
                         '00' * size, '00' * size, 0)
                    continue
                emit('ecdsa', size, point, hashlib.new(hash_name, bytes.fromhex(t['msg'])).hexdigest(),
                     sig[:2 * size], sig[2 * size:], int(t['result'] == 'valid'))


def ecdh():
    for brackets, f in records(ROOT / 'cavp/KAS_ECC_CDH_PrimitiveTest.txt'):
        size = 32 if brackets['name'] == 'P-256' else 48
        peer = '04' + f['QCAVSx'].rjust(2 * size, '0') + f['QCAVSy'].rjust(2 * size, '0')
        own = '04' + f['QIUTx'].rjust(2 * size, '0') + f['QIUTy'].rjust(2 * size, '0')
        emit('ecdh', size, peer, f['dIUT'].rjust(2 * size, '0'), f['ZIUT'].rjust(2 * size, '0'), 1)
        emit('public', size, f['dIUT'].rjust(2 * size, '0'), own)
    data = json.loads((ROOT / 'wycheproof/ecdh_secp256r1_ecpoint_test.json').read_text())
    for group in data['testGroups']:
        for t in group['tests']:
            private = t['private'][-64:].rjust(64, '0')
            result = {'valid': 1, 'invalid': 0, 'acceptable': 2}[t['result']]
            emit('ecdh', 32, t['public'], private, t['shared'], result)


kinds = {'sha': sha, 'gcm': gcm, 'ecdsa': ecdsa, 'ecdh': ecdh}
for kind in sys.argv[1:] or kinds:
    kinds[kind]()
