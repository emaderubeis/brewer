#!/bin/bash
# make_app.sh — wrap a compiled Brewer executable into a macOS application.
#
# Usage:
#   ./make_app.sh [options]
#
# Options:
#   -e FILE     compiled executable            (default: ./brewer)
#   -i FILE     icon: a square PNG (>= 512 px) or a ready .icns   (optional)
#   -o DIR      where to create Brewer.app  (default: current folder)
#   -v VERSION  version string shown in Finder (default: today's date)
#   --install   also copy the app to ~/Applications
#
# Example:
#   make
#   ./make_app.sh -i logo.png --install        (make app builds the same app without --install)
#
# Messages printed by the app (stdout/stderr) go to ~/Library/Logs/Brewer.log

set -euo pipefail

EXE=./brewer
ICON=""
OUTDIR=.
VERSION=$(date +%Y.%m.%d)
INSTALL=0
APPNAME=Brewer
BUNDLE_ID=org.radioastro.brewer      # same ID as in src/main.c

while [ $# -gt 0 ]; do
    case "$1" in
        -e) EXE=$2; shift 2 ;;
        -i) ICON=$2; shift 2 ;;
        -o) OUTDIR=$2; shift 2 ;;
        -v) VERSION=$2; shift 2 ;;
        --install) INSTALL=1; shift ;;
        -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
        *) echo "Unknown option: $1 (try --help)" >&2; exit 1 ;;
    esac
done

[ -f "$EXE" ] && [ -x "$EXE" ] || { echo "Executable not found: $EXE (run make first, or use -e)" >&2; exit 1; }
[ "$(uname)" = Darwin ] || echo "Note: not on macOS — building the bundle anyway; icon and signing steps are skipped."

# Homebrew prefix used at build time (/opt/homebrew on Apple silicon, /usr/local on Intel)
if command -v brew >/dev/null 2>&1; then BREW_PREFIX=$(brew --prefix)
elif [ -d /opt/homebrew ]; then BREW_PREFIX=/opt/homebrew
else BREW_PREFIX=/usr/local; fi

APP="$OUTDIR/$APPNAME.app"
echo "Creating $APP"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$EXE" "$APP/Contents/MacOS/brewer-bin"
chmod 755 "$APP/Contents/MacOS/brewer-bin"

# ---------------------------------------------------------------- launcher
# Apps started from Finder get almost no environment: tell GTK/GLib where
# Homebrew keeps icons, settings schemas and pixbuf loaders.
cat > "$APP/Contents/MacOS/$APPNAME" <<EOF
#!/bin/bash
HERE="\$(cd "\$(dirname "\$0")" && pwd)"
BREW="$BREW_PREFIX"
[ -d "\$BREW" ] || BREW=\$( [ -d /opt/homebrew ] && echo /opt/homebrew || echo /usr/local )
export PATH="\$BREW/bin:\$PATH"
export XDG_DATA_DIRS="\$BREW/share:\${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
if [ -z "\${GDK_PIXBUF_MODULE_FILE:-}" ]; then
    for f in "\$BREW"/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache; do
        [ -f "\$f" ] && export GDK_PIXBUF_MODULE_FILE="\$f"
    done
fi
# A locale with UTF-8 (Finder starts apps without LANG)
[ -n "\${LANG:-}" ] || export LANG="en_US.UTF-8"
cd "\$HOME"
LOG="\$HOME/Library/Logs/$APPNAME.log"
mkdir -p "\$(dirname "\$LOG")"
# Finder adds -psn_... on old systems; drop it
args=()
for a in "\$@"; do case "\$a" in -psn_*) ;; *) args+=("\$a") ;; esac; done
echo "=== \$(date) start \${args[*]:-}" >> "\$LOG"
exec "\$HERE/brewer-bin" "\${args[@]+"\${args[@]}"}" >> "\$LOG" 2>&1
EOF
chmod 755 "$APP/Contents/MacOS/$APPNAME"

# ---------------------------------------------------------------- icon
ICON_KEY=""
if [ -n "$ICON" ]; then
    case "$ICON" in
        *.icns)
            cp "$ICON" "$APP/Contents/Resources/$APPNAME.icns"; ICON_KEY=$APPNAME ;;
        *)
            if command -v sips >/dev/null && command -v iconutil >/dev/null; then
                SET=$(mktemp -d)/$APPNAME.iconset
                mkdir -p "$SET"
                for s in 16 32 128 256 512; do
                    sips -z $s $s "$ICON" --out "$SET/icon_${s}x${s}.png" >/dev/null
                    sips -z $((2*s)) $((2*s)) "$ICON" --out "$SET/icon_${s}x${s}@2x.png" >/dev/null
                done
                iconutil -c icns "$SET" -o "$APP/Contents/Resources/$APPNAME.icns"
                rm -rf "$(dirname "$SET")"
                ICON_KEY=$APPNAME
            else
                echo "Skipping icon: sips/iconutil not available (macOS only)."
            fi ;;
    esac
fi

# ---------------------------------------------------------------- Info.plist
cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key>                <string>$APPNAME</string>
    <key>CFBundleDisplayName</key>         <string>$APPNAME</string>
    <key>CFBundleIdentifier</key>          <string>$BUNDLE_ID</string>
    <key>CFBundleExecutable</key>          <string>$APPNAME</string>
    <key>CFBundlePackageType</key>         <string>APPL</string>
    <key>CFBundleShortVersionString</key>  <string>$VERSION</string>
    <key>CFBundleVersion</key>             <string>$VERSION</string>
    <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
    <key>LSMinimumSystemVersion</key>      <string>11.0</string>
    <key>LSApplicationCategoryType</key>   <string>public.app-category.education</string>
    <key>NSHighResolutionCapable</key>     <true/>
    <key>NSSupportsAutomaticGraphicsSwitching</key><true/>$( [ -n "$ICON_KEY" ] && printf '\n    <key>CFBundleIconFile</key>            <string>%s</string>' "$ICON_KEY" )
    <!-- FITS files: Brewer appears in "Open With"; it does not become the default app -->
    <key>UTImportedTypeDeclarations</key>
    <array>
        <dict>
            <key>UTTypeIdentifier</key>    <string>$BUNDLE_ID.fits</string>
            <key>UTTypeDescription</key>   <string>FITS image</string>
            <key>UTTypeConformsTo</key>    <array><string>public.data</string></array>
            <key>UTTypeTagSpecification</key>
            <dict>
                <key>public.filename-extension</key>
                <array><string>fits</string><string>fit</string><string>fts</string><string>fz</string></array>
                <key>public.mime-type</key> <string>image/fits</string>
            </dict>
        </dict>
    </array>
    <key>CFBundleDocumentTypes</key>
    <array>
        <dict>
            <key>CFBundleTypeName</key>    <string>FITS image</string>
            <key>CFBundleTypeRole</key>    <string>Viewer</string>
            <key>LSHandlerRank</key>       <string>Alternate</string>
            <key>LSItemContentTypes</key>  <array><string>$BUNDLE_ID.fits</string></array>
        </dict>
    </array>
</dict>
</plist>
EOF
command -v plutil >/dev/null && plutil -lint -s "$APP/Contents/Info.plist"
printf 'APPL????' > "$APP/Contents/PkgInfo"

# ---------------------------------------------------------------- checks
if command -v otool >/dev/null; then
    missing=$(otool -L "$APP/Contents/MacOS/brewer-bin" | awk 'NR>1{print $1}' | while read -r lib; do
        # skip @rpath/… and system libraries (since macOS 11 they live in the dyld cache, not on disk);
        # no "case" here: bash 3.2 misparses it inside $( )
        if [ "${lib#@}" = "$lib" ] && [ "${lib#/usr/lib/}" = "$lib" ] && [ "${lib#/System/}" = "$lib" ] &&
           [ ! -e "$lib" ]; then echo "$lib"; fi; done)
    if [ -n "$missing" ]; then
        echo "Warning: these libraries are missing on this Mac:"; echo "$missing"
    fi
    if otool -L "$APP/Contents/MacOS/brewer-bin" | grep -q "$BREW_PREFIX"; then
        echo "Uses Homebrew libraries in $BREW_PREFIX: the app runs on Macs with the same Homebrew packages."
    fi
fi

# ---------------------------------------------------------------- signing
if command -v codesign >/dev/null; then
    xattr -cr "$APP" 2>/dev/null || true
    codesign --force --deep --sign - "$APP"     # ad-hoc signature: fine for your own Mac
    echo "Signed (ad hoc)."
fi

if [ "$INSTALL" = 1 ]; then
    mkdir -p "$HOME/Applications"
    rm -rf "$HOME/Applications/$APPNAME.app"
    cp -R "$APP" "$HOME/Applications/"
    echo "Installed to ~/Applications/$APPNAME.app"
    APP="$HOME/Applications/$APPNAME.app"
fi

# make Finder/Launch Services notice the app and its FITS file type
LSREG=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister
[ -x "$LSREG" ] && "$LSREG" -f "$APP" >/dev/null 2>&1 || true

echo "Done: $APP"
echo "Start it from Finder, or:  open \"$APP\""
echo "With a file:               open -a \"$APP\" --args /path/to/image.fits"
echo "Log file:                  ~/Library/Logs/$APPNAME.log"
