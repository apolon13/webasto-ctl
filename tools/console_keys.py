"""Generate private build inputs once. Existing keys are preserved."""
from pathlib import Path
import os
import secrets

main = Path(__file__).resolve().parents[1] / "main"
for name, symbol in [("web", "webKey"), ("bridge", "bridgeKey")]:
    path = main / (name + "_key.hpp")
    if not path.exists():
        with os.fdopen(os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600), "w") as f:
            f.write('constexpr char ' + symbol + '[] = "' + secrets.token_hex(16) + '";\n')
        print("Created", path.name)
