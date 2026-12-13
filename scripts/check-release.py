"""Check the staged player without printing private strings from its contents."""
import hashlib
from pathlib import Path
import re
import sys

root = Path(__file__).resolve().parents[1]
version = re.search(r'^#define WAVE_VERSION "([^"]+)"', (root/'src/player/wave_config.h').read_text(), re.M)[1]
target = root/'release'/f'gta-my-wave-{version}.elf'
data = target.read_bytes()
if not data.startswith(b'\x7fELF') or b'custom-'+version.encode() not in data:
    sys.exit('Wrong ELF format or version')
for item in ('src/svc/radio_svc.elf', 'src/svc/shellui_overlay.elf', 'assets/index.html'):
    content = (root/item).read_bytes()
    if not content or content not in data:
        sys.exit(f'Missing or outdated embedded file: {item}')
if re.search(rb'(?i)(?:/home/|/Users/|/mnt/[a-z]/Users/|[a-z]:\\Users\\)[^/\\\x00]+[/\\]', data):
    sys.exit('Local home directory detected. Rebuild dependencies with a neutral prefix.')
digest = hashlib.sha256(data).hexdigest()
if f'{digest}  {target.name}' not in (root/'release/SHA256SUMS').read_text().splitlines():
    sys.exit('SHA256SUMS does not match the candidate ELF')
print(f'PASS: {target.name}, embedded files, home path scan and SHA-256')
