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
body=body.replace('// DERIVE',part('static bool derive(', 'static bx_state_t discover').replace('bool derive(', 'bool derive_pair('))
body=body.replace('// DISCOVER',part('static bx_state_t discover','static int open_link'))
body=body.replace('// TRANSFER',part('static bool exact','static void exchange_worker'))
body=body.replace('// GESTURE',ui[ui.index('static int64_t tap_at'):ui.index('static void jump(')].replace('#endif','',1))
body=body.replace('// BUTTONS',ui[ui.index('static lv_obj_t *swap_ok'):ui.index('static lv_obj_t *swap_button')])
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)
    (p/'test.c').write_text(body)
    subprocess.run(['cc','-std=gnu11','-Wall','-Werror','-Wno-unused-variable',
        '-I',str(muse),'-I',str(main),str(p/'test.c'),'-o',str(p/'test'),'-lz'],check=True)
    subprocess.run([str(p/'test')],check=True,timeout=15)
    mgr=(main/'wifi_mgr.c').read_text()
    radio=(root/'tests/exchange_radio.c').read_text()
    (p/'radio.c').write_text(radio.replace('// RESTORE',mgr[mgr.index('bool wifi_mgr_restore_pending('):]))
    subprocess.run(['cc','-std=gnu11','-Wall','-Werror',str(p/'radio.c'),'-o',str(p/'radio')],check=True)
    subprocess.run([str(p/'radio')],check=True,timeout=5)
    effects=(muse/'muse_swap_fx.c').read_text()
    fx=(root/'tests/swap_fx_host.c').read_text()
    (p/'fx.c').write_text(fx.replace('// EFFECTS',effects[effects.index('enum { SIDE'):]))
    subprocess.run(['cc','-std=gnu11','-Wall','-Werror','-I',str(muse),str(p/'fx.c'),
                    '-o',str(p/'fx'),'-lm'],check=True)
    subprocess.run([str(p/'fx')],check=True,timeout=5)
