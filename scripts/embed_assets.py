from pathlib import Path
root = Path(__file__).resolve().parents[1]
with (root / 'src/player/wave_assets.h').open('w', encoding='ascii') as out:
    for symbol, filename in [('wave_html', 'index.html'), ('wave_ca', 'cacert.pem')]:
        data = (root / 'assets' / filename).read_bytes() + b'\0'
        out.write('static const unsigned char ' + symbol + '[] = {\n')
        for offset in range(0, len(data), 24):
            out.write(','.join(str(n) for n in data[offset:offset+24]) + ',\n')
        out.write('};\n')
