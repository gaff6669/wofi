"""Check socket lifecycle decisions with a mocked transport (host cc)."""
from pathlib import Path
import subprocess
import tempfile

src = next((Path(__file__).resolve().parents[1] / "BadgeFirmware").glob(
    "*/esp32/components/muse/muse_xz_session.c")).read_text(encoding="utf8")
start = src.index("static bool closed_session(void)")
helper = src[start:src.index("\n}", start) + 2]
event = src[src.index("case WEBSOCKET_EVENT_CLOSED:"):src.index("case WEBSOCKET_EVENT_DISCONNECTED:")]
code = """
#include <stdbool.h>
#include <stdatomic.h>
#include <assert.h>
enum { WEBSOCKET_EVENT_CLOSED };
static atomic_bool s_peer_closed, s_hello_done, s_channel_open;
static bool s_ws, connected;
static bool esp_websocket_client_is_connected(bool handle) {
    assert(handle);
    return connected;
}
""" + helper + """
int main(void) {
    assert(!closed_session());
    s_ws = true;
    assert(!closed_session()); /* still handshaking */
    connected = s_channel_open = s_hello_done = true;
    assert(!closed_session());
    connected = false;
    assert(closed_session()); /* before event delivery */
    switch (WEBSOCKET_EVENT_CLOSED) {
""" + event + """
    }
    assert(!s_channel_open && !s_hello_done && closed_session());
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = str(Path(tmp) / "close")
    subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                   input=code.encode(), check=True)
    subprocess.run([exe], check=True)
print("PASS voice socket lifecycle")
