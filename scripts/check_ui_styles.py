"""Reject UI styling outside the shared theme and components."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]


def check():
    errors = []
    for source in sorted((ROOT / "cpp/src").glob("*")):
        if source.suffix not in {".cpp", ".h"}:
            continue
        text = source.read_text(encoding="utf-8-sig")
        for number, line in enumerate(text.splitlines(), 1):
            rule = None
            if re.search(r"\bWorkspaceSheet\b", line) or re.search(r"set(?:WindowFlags?|Parent).*Qt::(?:Widget|SubWindow)\b", line):
                rule = "Dialogs must remain top-level windows; use DialogWindows, never embed popup forms."
            elif re.search(r"new\s+Q(?:Dialog|FileDialog|ColorDialog)\s*\(", line):
                rule = "Use OperationDialog/FilePickerDialog/ColorPickerDialog with DialogWindows."
            elif "setStyleSheet" in line and source.name != "ui_theme.cpp":
                rule = "Use Theme::style; local stylesheets can override shared states."
            elif re.search(r"#[0-9a-fA-F]{6,8}\b", line):
                rule = "Put UI colors or color presets in cpp/resources/theme.json."
            elif "setWindowFlags" in line and source.name not in {"workspace_widgets.cpp", "animated_menu.cpp", "ui_theme.cpp"}:
                rule = "Use PanelWindow, ConfirmationDialog or DialogWindows for window chrome."
            elif "new QMessageBox" in line:
                rule = "Use the shared ConfirmationDialog component."
            elif re.search(r"new\s+QPushButton\b", line) and source.name != "ui_theme.cpp":
                rule = "Create text actions with Theme::button."
            elif re.search(r"(?:font-size|border-radius|background-color)\s*:", line) and source.name != "ui_theme.cpp":
                rule = "Put visual rules in cpp/resources/ui.qss."
            elif re.search(r"QFont\s*\(", line) and source.name not in {"ui_theme.cpp", "preview_pane.cpp"}:
                rule = "Use Theme::font; font asset previews are the only content exception."
            if rule:
                errors.append(f"{source.relative_to(ROOT)}:{number}: {rule}")
    qss = (ROOT / "cpp/resources/ui.qss").read_text(encoding="utf-8")
    import json
    tokens = json.loads((ROOT / "cpp/resources/theme.json").read_text(encoding="utf-8"))
    if re.search(r"font-size\s*:\s*\d", qss):
        errors.append("ui.qss: Use a shared font_sizes token for every UI font size.")
    for role, spec in tokens["fonts"].items():
        if spec["size"] not in tokens["font_sizes"]:
            errors.append(f"theme.json: Font {role} must reference a font_sizes group.")
    for mode in ("dark", "light"):
        for name in set(re.findall(r"@([a-z_][a-z0-9_]*)@", qss)):
            if name not in tokens[mode] and name not in tokens["metrics"] and name not in tokens["font_sizes"]:
                errors.append(f"ui.qss: Missing {mode} token: {name}")
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    print("Shared UI style rules passed.")
    return 0


if __name__ == "__main__":
    sys.exit(check())
