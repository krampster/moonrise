import re
import sys
from pathlib import Path
from datetime import datetime, timezone
try:
    from zoneinfo import ZoneInfo
except ImportError:
    from backports.zoneinfo import ZoneInfo

# Treat stored epochs as if they were local America/Los_Angeles timestamps
# and convert them to correct UTC epochs (adds 7 or 8 hours as appropriate).
TZ = ZoneInfo("America/Los_Angeles")

INT_RE = re.compile(r"\b(\d+)(L?)\b")

def convert_integer_token(tok: str, suffix: str) -> str:
    orig = int(tok)
    # Only convert large integers (likely epochs); skip small numbers like array sizes.
    if orig <= 3000:
        return tok + suffix
    # Determine the Pacific offset at the instant represented by orig (as stored).
    # The stored values were created by treating Pacific wall-clock as UTC, so adding
    # the negative of the local utcoffset recovers the correct UTC epoch.
    try:
        local_dt = datetime.fromtimestamp(orig, TZ)
        off = local_dt.utcoffset()
        if off is None:
            return tok + suffix
        # Subtract the local UTC offset (7 or 8 hours) to correct the stored value.
        new_ts = orig + int(off.total_seconds())
        return str(new_ts) + suffix
    except Exception:
        return tok + suffix

def process(path: Path):
    raw = path.read_text()
    backup = path.with_suffix(path.suffix + ".bak")
    backup.write_text(raw)
    # Replace every integer token > 3000 by adding the Pacific offset at that instant.
    replaced = 0
    def repl(m):
        nonlocal replaced
        tok, suf = m.group(1), m.group(2)
        new = convert_integer_token(tok, suf)
        if new != tok + suf:
            replaced += 1
        return new

    out = INT_RE.sub(repl, raw)
    if replaced == 0:
        print("No epoch-like integers found to convert.")
    else:
        path.write_text(out)
        print(f"Updated {path} — converted {replaced} integer(s). Backup: {backup}")

if __name__ == "__main__":
    if len(sys.argv) != 2:
        print("Usage: python3 convert_fullmoondates.py /path/to/fullmoondates.h")
        sys.exit(1)
    process(Path(sys.argv[1]))