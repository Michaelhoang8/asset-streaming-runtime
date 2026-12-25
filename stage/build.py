"""Pack the page into one file that opens anywhere. python stage/build.py"""

import base64
import json
import re
from pathlib import Path

HERE = Path(__file__).resolve().parent


def page():
    def read(name):
        return (HERE / name).read_text(encoding="utf-8")

    def data(path):
        return base64.b64encode(path.read_bytes()).decode()

    out = read("page/source.html")
    props = {p.stem: data(p) for p in sorted((HERE / "props").glob("*.webp"))}
    parts = {
        "@@SHOW@@": data(HERE / "page/Limelight.woff2"),
        "@@TEXT@@": data(HERE / "page/Mulish.woff2"),
        "@@DATA@@": read("show.json").strip(),
        "@@PROPS@@": json.dumps(props),
        "@@CODE@@": re.sub(r"^export ", "", read("stage.js") + read("page/page.js"), flags=re.M),
    }
    for key, value in parts.items():
        out = out.replace(key, value)
    return out


if __name__ == "__main__":
    (HERE / "index.html").write_text(page(), encoding="utf-8", newline="\n")
