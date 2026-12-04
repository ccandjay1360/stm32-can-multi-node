from pathlib import Path
import json, sys
project = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(project / "scripts"))
from cubemx_sync import snapshot_debug
snapshot_debug(project)
(project / ".cubemx/sync-status.json").write_text(json.dumps({"status":"GENERATING"}), encoding="utf-8")
