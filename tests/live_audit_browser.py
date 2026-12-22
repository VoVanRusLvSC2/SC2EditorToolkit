"""Opt-in repeated native resource audit on a private Editor copy."""
import argparse
import json
import tempfile
import time
from pathlib import Path

from live_parallel_workers import sha
from sc2native.session import Worker


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--map", type=Path, required=True)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--present", required=True, help="Known existing merged resource")
    parser.add_argument("--missing", required=True, help="Known absent merged resource")
    args = parser.parse_args()
    paths = [args.present, args.missing]
    if any(not p or any(c in p for c in "\r\n\0") for p in paths) or paths[0].casefold() == paths[1].casefold():
        parser.error("Supply two distinct single-line resource paths")
    source = args.map.resolve(strict=True)
    before = sha(source)
    directory = Path(tempfile.mkdtemp(prefix="audit-browser-", dir=args.work))
    print(directory, flush=True)
    worker = Worker(directory / "runtime")
    try:
        worker.ensure(source, render_backend="legacy")
        for index in range(3):
            batch = directory / f"batch-{index}"
            batch.mkdir()
            request = batch / "paths.txt"
            request.write_text("\n".join(paths) + "\n", encoding="utf-8", newline="\n")
            started = time.monotonic()
            worker._native(batch, "data-audit-files", map_path=request)
            result = json.loads((batch / "01-data-audit-files" / "Native.data.json").read_text(encoding="utf-8"))
            expected = [{"path": p, "status": s} for p, s in zip(paths, ("present", "missing"))]
            assert result["source"] == "original merged Archive Browser" and result["complete"] is True
            assert result["resources"] == expected, result
            print(f"Batch {index + 1} verified in {time.monotonic() - started:.1f} seconds", flush=True)
    finally:
        worker.close()
        assert sha(source) == before, "Input archive changed"


if __name__ == "__main__":
    main()
