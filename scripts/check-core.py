import os
from pathlib import Path
import subprocess
import tempfile
root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    binary = str(Path(work) / 'core')
    subprocess.run(['cc', '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-g', '-Wall', '-Wextra', '-Werror',
                    '-DWAVE_DIR="' + work + '"', '-I' + os.environ.get('HOST_CURL_INCLUDE', str(root / '.deps/curl-8.24.0/include')),
                    str(root / 'scripts/check-core.c'),
                    str(root / 'src/player/wave_log.c'), str(root / 'src/third_party/cJSON.c'),
                    '-I' + os.environ.get('HOST_OPENSSL_INCLUDE', '/usr/include'), '-l:libcurl.so.4', '-l:libcrypto.so.3', '-lpthread', '-o', binary], check=True)
    subprocess.run([binary], check=True, timeout=30)
