#!/usr/bin/env bash
# Builds what a user installs on the computer into output/tools: the command line tool ev3
# and the extensions for VS Code and IntelliJ IDEA. Needs build/java/bricked.jar and
# build/lib/libev3core.so.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
here="$root/tools"
out="${1:-$root/output/tools}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$out"
repository="$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["repository"]["url"].removesuffix(".git"))' "$here/vscode/package.json")"
grep -qF "\"${repository#https://github.com/}\"" "$here/ev3/ev3tool/__init__.py" || { echo "tools: another project is in ev3tool/__init__.py than in vscode/package.json" >&2; exit 1; }
version="$(cat "$root/VERSION")"

# ---- the API of all languages, the tool has it inside
sdk="$work/ev3/sdk"
mkdir -p "$sdk"/{java,python,lib,include/ev3}
cp "$root/build/java/bricked.jar" "$sdk/java/"
cp "$root/system/libev3core/bindings/python/ev3core.py" "$sdk/python/"
cp "$root/build/lib/libev3core.so" "$sdk/lib/"
cp "$root"/system/libev3core/include/ev3/* "$sdk/include/ev3/"

# ---- ev3.pyz, one file for all systems
cp -r "$here/ev3/ev3tool" "$work/ev3/"
rm -rf "$work/ev3/ev3tool/__pycache__"
printf 'import sys\n\nfrom ev3tool.cli import main\n\nsys.exit(main())\n' > "$work/ev3/__main__.py"
python3 -m zipapp "$work/ev3" -c -p '/usr/bin/env python3' -o "$out/ev3.pyz"
cp "$here/ev3/ev3.cmd" "$here/ev3/ev3" "$here/ev3/install.py" "$out/"
chmod 755 "$out/ev3" "$out/ev3.pyz"

# ---- extension for VS Code, a .vsix is a zip with two lists
vsix="$work/vsix"
mkdir -p "$vsix"
cp -r "$here/vscode" "$vsix/extension"
cp "$out/ev3.pyz" "$vsix/extension/"
cp "$root/LICENSE" "$vsix/extension/LICENSE.txt"
cp "$root/THIRD_PARTY.md" "$vsix/extension/"
rm -rf "$vsix/extension/images"   # the store shows them from GitHub
sed -i "s|](images/|]($(sed 's|github.com|raw.githubusercontent.com|' <<<"$repository")/main/tools/vscode/images/|" "$vsix/extension/README.md"
sed -i "s|^  \"version\": .*|  \"version\": \"$version\",|" "$vsix/extension/package.json"
python3 - "$vsix" "$out/ev3-vscode.vsix" <<'PY'
import json, pathlib, sys, zipfile
from xml.sax.saxutils import escape

root, out = pathlib.Path(sys.argv[1]), sys.argv[2]
p = json.loads((root / "extension/package.json").read_text())
repository = p["repository"]["url"]
links = {"Source": repository, "Getstarted": repository, "GitHub": repository, "Support": p["bugs"]["url"], "Learn": p["homepage"]}
properties = "".join(f'<Property Id="Microsoft.VisualStudio.Services.Links.{k}" Value="{escape(v)}"/>' for k, v in links.items())
banner = p["galleryBanner"]
manifest = f"""<?xml version="1.0" encoding="utf-8"?>
<PackageManifest Version="2.0.0" xmlns="http://schemas.microsoft.com/developer/vsx-schema/2011">
  <Metadata>
    <Identity Language="en-US" Id="{p['name']}" Version="{p['version']}" Publisher="{p['publisher']}"/>
    <DisplayName>{escape(p['displayName'])}</DisplayName>
    <Description xml:space="preserve">{escape(p['description'])}</Description>
    <Tags>{','.join(p['keywords'])}</Tags>
    <Categories>{','.join(p['categories'])}</Categories>
    <GalleryFlags>Public</GalleryFlags>
    <License>extension/LICENSE.txt</License>
    <Icon>extension/{p['icon']}</Icon>
    <Properties><Property Id="Microsoft.VisualStudio.Code.Engine" Value="{escape(p['engines']['vscode'])}"/>
      <Property Id="Microsoft.VisualStudio.Code.ExtensionKind" Value="workspace"/>
      <Property Id="Microsoft.VisualStudio.Services.Branding.Color" Value="{banner['color']}"/>
      <Property Id="Microsoft.VisualStudio.Services.Branding.Theme" Value="{banner['theme']}"/>
      <Property Id="Microsoft.VisualStudio.Services.GitHubFlavoredMarkdown" Value="true"/>
      <Property Id="Microsoft.VisualStudio.Services.Content.Pricing" Value="{p['pricing']}"/>
      {properties}</Properties>
  </Metadata>
  <Installation><InstallationTarget Id="Microsoft.VisualStudio.Code"/></Installation>
  <Dependencies/>
  <Assets>
    <Asset Type="Microsoft.VisualStudio.Code.Manifest" Path="extension/package.json" Addressable="true"/>
    <Asset Type="Microsoft.VisualStudio.Services.Content.Details" Path="extension/README.md" Addressable="true"/>
    <Asset Type="Microsoft.VisualStudio.Services.Content.Changelog" Path="extension/CHANGELOG.md" Addressable="true"/>
    <Asset Type="Microsoft.VisualStudio.Services.Content.License" Path="extension/LICENSE.txt" Addressable="true"/>
    <Asset Type="Microsoft.VisualStudio.Services.Icons.Default" Path="extension/{p['icon']}" Addressable="true"/>
  </Assets>
</PackageManifest>"""
types = {f.suffix[1:] for f in root.rglob("*") if f.suffix} | {"vsixmanifest"}
known = {"md": "text/markdown", "txt": "text/plain", "svg": "image/svg+xml", "html": "text/html", "js": "application/javascript", "json": "application/json", "vsixmanifest": "text/xml", "png": "image/png"}
content = '<?xml version="1.0" encoding="utf-8"?><Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">' + "".join(
    f'<Default Extension=".{t}" ContentType="{known.get(t, "application/octet-stream")}"/>' for t in sorted(types)) + "</Types>"
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("extension.vsixmanifest", manifest)
    z.writestr("[Content_Types].xml", content)
    for f in sorted(root.rglob("*")):
        if f.is_file():
            z.write(f, f.relative_to(root).as_posix())
PY

# ---- plugin for IntelliJ IDEA, compiled with the libraries of an installed IDEA
idea="${EV3_IDEA:-}"
if [[ -z "$idea" ]]; then
    for d in "/mnt/c/Program Files/JetBrains/IntelliJ IDEA CE" /opt/idea* "$HOME"/idea*; do
        if [[ -d "$d/lib" ]]; then idea="$d"; fi
    done
fi
if [[ ! -d "$idea/lib" ]] || ! javac --release 21 --version >/dev/null 2>&1; then
    echo "tools: no IntelliJ IDEA or JDK 21 here, its plugin is not built (set EV3_IDEA to the folder of IDEA)"
    exit 0
fi
plugin="$work/plugin/ev3-intellij/lib"
mkdir -p "$plugin" "$work/classes"
javac --release 21 -proc:none -nowarn -encoding UTF-8 -cp "$idea/lib/*" -d "$work/classes" "$here"/intellij/src/dev/bricked/idea/*.java
cp -r "$here/intellij/resources/." "$work/classes/"
sed -i "s|@REPOSITORY@|$repository|g; s|<version>.*</version>|<version>$version</version>|" "$work/classes/META-INF/plugin.xml"
jar --create --file "$plugin/ev3-intellij.jar" -C "$work/classes" .
cp "$out/ev3.pyz" "$plugin/"
cp "$root/LICENSE" "$root/THIRD_PARTY.md" "$plugin/.."
rm -f "$out/ev3-intellij.zip"
(cd "$work/plugin" && python3 -m zipfile -c "$out/ev3-intellij.zip" ev3-intellij)
