from pathlib import Path

Import("env")

project_dir = Path(env.subst("$PROJECT_DIR"))
build_dir = Path(env.subst("$BUILD_DIR"))
build_dir.mkdir(parents=True, exist_ok=True)
schema = (project_dir / "shared" / "settings.json").read_text(encoding="utf-8")
header = build_dir / "OpenChatSettings.h"
source = '#pragma once\nconstexpr char settingsJson[] = R"openchat(' + schema + ')openchat";\n'
if not header.exists() or header.read_text(encoding="utf-8") != source:
    header.write_text(source, encoding="utf-8")
env.Append(CPPPATH=[str(build_dir)])
