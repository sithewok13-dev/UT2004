#!/usr/bin/env python3
"""Add a release to the AltStore / SideStore source (altstore-source.json).

Copied from the owner's Wolf3D port (sithewok13-dev/ECWolf). A release run
of the iOS workflow calls this after it has published an ios-v* release,
with the .ipa it just built and uploaded:

    python3 packaging/ios/update_altstore_source.py \
        --source packaging/ios/altstore-source.json \
        --tag ios-v0.1 --notes packaging/ios/RELEASE_NOTES_ios-v0.1.md \
        --ipa UT2004.ipa

For each .ipa it reads the bundle id, version, build number and minimum iOS
version from the app's own Info.plist, finds the app in the source by its
bundle id, and puts a new entry at the top of its "versions" list: the size
and SHA-256 of the file, the date, a download link to that release's asset,
and a short summary of the "New since" list from the release notes,
with a link to the release page.

AltStore and SideStore refuse a download whose version and build number
differ from the entry's, so those come from the file itself. They also tell
versions apart by version plus build number, so an older entry with the same
pair, or one for the same tag (a re-run of a release), is replaced instead of
kept twice. An entry for the ios-latest test build (which changes with
every push, so its file stops matching the entry) is dropped once a
numbered release is added. Standard library only. Exits non-zero, leaving the file as it
was, if anything doesn't add up.

Until a numbered release is out, every push that publishes ios-latest makes
it the Latest release (the owner's call, Dec 2026: every new build goes to
everyone), and its run calls this with --tag ios-latest and --description
instead of --notes. Once a numbered release is out, the source stays on it:
a push run calls this with --drop-latest instead, which only removes any
ios-latest entry still in the source (left there if the release run's own
update failed, or if the numbered release was made by hand), so its Latest
release and the source agree and no entry's size and SHA-256 go stale.

    python3 packaging/ios/update_altstore_source.py \
        --source packaging/ios/altstore-source.json --drop-latest

    python3 packaging/ios/update_altstore_source.py \
        --source packaging/ios/altstore-source.json \
        --tag ios-latest --description "Build 30 · 2026-12-20 ..." \
        --ipa UT2004.ipa

That puts the build at the top (marketingVersion "build <n>": the
app's build number, or --build if given, so it matches the release's
"Build <n>" line), replacing the earlier ios-latest entry; numbered
releases' entries stay below it. Tags: ios-v... or v... (SotE's).
"""

import argparse
import datetime
import hashlib
import json
import os
import plistlib
import re
import sys
import tempfile
import zipfile

DOWNLOAD = "https://github.com/{repo}/releases/download/{tag}/{asset}"
MAX_ITEMS = 8
MAX_CHARS = 1200


def read_ipa(path):
    """Info.plist of the one .app in Payload/, plus size and SHA-256."""
    with zipfile.ZipFile(path) as z:
        names = [n for n in z.namelist()
                 if re.fullmatch(r"Payload/[^/]+\.app/Info\.plist", n)]
        if len(names) != 1:
            raise SystemExit(f"{path}: expected one Payload/*.app/Info.plist, found {len(names)}")
        info = plistlib.loads(z.read(names[0]))
    sha = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            sha.update(block)
    for key in ("CFBundleIdentifier", "CFBundleShortVersionString", "CFBundleVersion"):
        if not isinstance(info.get(key), str) or not info[key]:
            raise SystemExit(f"{path}: Info.plist has no {key}")
    return info, os.path.getsize(path), sha.hexdigest()


def plain(text):
    """Markdown to plain text: links to their text, no bold, italics or code marks."""
    text = re.sub(r"\[([^\]]+)\]\([^)]+\)", r"\1", text)
    text = re.sub(r"\*\*|__|`", "", text)
    text = re.sub(r"(?<![\w*])\*([^*]+)\*(?![\w*])", r"\1", text)
    return " ".join(text.split())


def summary(notes_path, tag, repo):
    """The 'New since' list under '### What's in <tag>', one short line per item."""
    with open(notes_path, encoding="utf-8") as f:
        lines = f.read().splitlines()
    heading = f"### What's in {tag}"
    if heading not in lines:
        raise SystemExit(f"{notes_path}: no line {heading!r}")
    items, intro = [], None
    for line in lines[lines.index(heading) + 1:]:
        if line.startswith("### ") or line.strip() == "---":
            break
        if items and not line.startswith("- ") and line.strip():
            break  # the next "Added in ..." paragraph: older releases
        if line.startswith("- "):
            item = line[2:]
            bold = re.match(r"\*\*(.+?)\*\*", item)
            if bold:
                # The bold lead phrase is the item's own headline
                item = bold.group(1)
            else:
                item = re.split(r"(?<=[.!?])\s", plain(item), maxsplit=1)[0]
            items.append("- " + plain(item).rstrip(":").strip())
        elif line.strip() and intro is None:
            intro = plain(line)
    if not items:
        raise SystemExit(f"{notes_path}: no list items under {heading!r}")
    text = "\n".join(([intro] if intro else []) + items[:MAX_ITEMS])
    if len(text) > MAX_CHARS:
        text = text[:MAX_CHARS - 1].rsplit("\n", 1)[0] + "\n..."
    return text + f"\n\nFull notes: https://github.com/{repo}/releases/tag/{tag}"


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--source", required=True)
    p.add_argument("--tag", help="the release's tag (not with --drop-latest)")
    p.add_argument("--drop-latest", action="store_true",
                   help="only remove any ios-latest entry (once a numbered release is out)")
    p.add_argument("--notes", help="the release notes (numbered releases)")
    p.add_argument("--description", help="the entry's text (ios-latest)")
    p.add_argument("--ipa", action="append", help="the .ipa (not with --drop-latest)")
    p.add_argument("--repo", default=os.environ.get("GITHUB_REPOSITORY"), help="owner/name (default: $GITHUB_REPOSITORY)")
    p.add_argument("--build", help="the build number shown for ios-latest (default: the app's CFBundleVersion)")
    p.add_argument("--date", help="ISO 8601 (default: now, UTC)")
    a = p.parse_args()

    if a.drop_latest:
        if a.tag or a.ipa or a.notes or a.description:
            raise SystemExit("--drop-latest takes only --source")
        return drop_latest(a.source)
    if not a.tag or not a.ipa:
        raise SystemExit("--tag and --ipa are needed (or --drop-latest)")
    if not a.repo:
        raise SystemExit("--repo is needed (GITHUB_REPOSITORY isn't set)")
    latest = a.tag == "ios-latest"
    if not latest and not re.fullmatch(r"(ios-)?v[0-9][0-9A-Za-z.\-]*", a.tag):
        raise SystemExit(f"tag {a.tag!r} doesn't look like a release tag (ios-v..., v... or ios-latest)")
    date = a.date or datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    if latest:
        if not a.description:
            raise SystemExit("--tag ios-latest needs --description")
        notes = a.description.strip()
    else:
        if not a.notes:
            raise SystemExit("a numbered release needs --notes")
        notes = summary(a.notes, a.tag, a.repo)

    with open(a.source, encoding="utf-8") as f:
        source = json.load(f)
    apps = {app["bundleIdentifier"]: app for app in source.get("apps", [])}

    for ipa in a.ipa:
        info, size, sha = read_ipa(ipa)
        bundle_id = info["CFBundleIdentifier"]
        app = apps.get(bundle_id)
        if app is None:
            raise SystemExit(f"{ipa}: bundle id {bundle_id} isn't in {a.source}")
        entry = {
            "version": info["CFBundleShortVersionString"],
            "buildVersion": info["CFBundleVersion"],
            "marketingVersion": f"build {a.build or info['CFBundleVersion']}" if latest else a.tag,
            "date": date,
            "localizedDescription": notes,
            "downloadURL": DOWNLOAD.format(repo=a.repo, tag=a.tag, asset=os.path.basename(ipa)),
            "size": size,
            "sha256": sha,
        }
        if info.get("MinimumOSVersion"):
            entry["minOSVersion"] = info["MinimumOSVersion"]
        same = lambda v: ((not latest and v.get("marketingVersion") == a.tag) or
                          "/releases/download/ios-latest/" in v.get("downloadURL", "") or
                          (v.get("version"), v.get("buildVersion")) == (entry["version"], entry["buildVersion"]))
        # Newest first, by build number (each CI run's own, rising): a re-run of
        # an older release goes back in its place, not on top
        def build(v):
            try: return int(v.get("buildVersion", 0))
            except (TypeError, ValueError): return 0
        app["versions"] = sorted([entry] + [v for v in app.get("versions", []) if not same(v)],
                                 key=build, reverse=True)
        update_top(app)
        print(f"{bundle_id}: {entry['marketingVersion']} = {entry['version']} ({entry['buildVersion']}), {size} bytes")

    write(a.source, source)


def update_top(app):
    """The newest entry's details, for older AltStore and SideStore versions
    that only read these app-level keys."""
    top = app["versions"][0]
    app.update(version=top["version"], versionDate=top["date"],
               versionDescription=top["localizedDescription"],
               downloadURL=top["downloadURL"], size=top["size"])


def write(path, source):
    tmp = tempfile.NamedTemporaryFile("w", encoding="utf-8", delete=False,
                                      dir=os.path.dirname(os.path.abspath(path)))
    with tmp:
        json.dump(source, tmp, indent=2, ensure_ascii=False)
        tmp.write("\n")
    os.replace(tmp.name, path)


def drop_latest(path):
    """Removes every ios-latest entry. The file is left untouched if it has
    none, so the workflow sees no change and commits nothing."""
    with open(path, encoding="utf-8") as f:
        source = json.load(f)
    dropped = 0
    for app in source.get("apps", []):
        versions = app.get("versions", [])
        kept = [v for v in versions if "/releases/download/ios-latest/" not in v.get("downloadURL", "")]
        if len(kept) == len(versions):
            continue
        if not kept:
            # The numbered release's own entry is missing too (its run's update failed): only a
            # re-run of that release run can add it
            # Left as it is with a warning, not an error: failing here would fail every later push
            # run, and a release made by hand has no run to re-run.
            print(f"::warning::{app.get('bundleIdentifier')}: only ios-latest entries, none would be left;"
                  " left as it is. Re-run the numbered release's run (or, for a release made by hand,"
                  " run this script with --tag and --ipa) to add its entry")
            continue
        dropped += len(versions) - len(kept)
        app["versions"] = kept
        update_top(app)
        print(f"{app.get('bundleIdentifier')}: dropped the ios-latest entry, top is now {kept[0].get('marketingVersion')}")
    if dropped:
        write(path, source)
    else:
        print("No ios-latest entry in the source")


if __name__ == "__main__":
    sys.exit(main())
