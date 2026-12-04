from pathlib import Path
import json, sys, traceback
project = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(project / "scripts"))
try:
    from cubemx_sync import sync
    sync(project)
    (project / ".cubemx/last-sync-error.log").unlink(missing_ok=True)
except Exception:
    error = traceback.format_exc()
    (project / ".cubemx/last-sync-error.log").write_text(error, encoding="utf-8")
    (project / ".cubemx/sync-status.json").write_text(json.dumps({"status":"FAILED","error":error}), encoding="utf-8")
    raise
