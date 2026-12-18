"""Host exercise of the firmware discovery loop, frame exchange and gesture handler."""
from pathlib import Path
import tempfile, subprocess
root = Path(__file__).resolve().parents[1]
fw = next((root/'BadgeFirmware').glob('*/esp32'))
muse = fw/'components/muse'
main = fw/'main'
src = (main/'badge_exchange.c').read_text()
ui = (muse/'muse_gojo_ui.c').read_text()
def part(a,b):
    return src[src.index(a):src.index(b)]
mock=(root/'tests/exchange_host.c').read_text()
body=mock.replace('// STATE',part('static portMUX_TYPE','static bool new_key'))
body=body.replace('// DISCOVER',part('static bx_state_t discover','static int open_link'))
body=body.replace('// TRANSFER',part('static bool exact','static void exchange_worker'))
body=body.replace('// GESTURE',ui[ui.index('static int64_t tap_at'):ui.index('static void jump(')].replace('#endif','',1))
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)
    (p/'test.c').write_text(body)
    subprocess.run(['cc','-std=gnu11','-Wall','-Werror','-Wno-unused-variable',
        '-I',str(muse),'-I',str(main),str(p/'test.c'),'-o',str(p/'test'),'-lz'],check=True)
    subprocess.run([str(p/'test')],check=True,timeout=15)
