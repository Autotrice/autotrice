#!/usr/bin/env python3
"""Version and flower codename of the next server release (docs/releasing.md).

    python3 scripts/release_plan.py [--version X.Y.Z] [--codename NAME]

Prints `version=`, `codename=`, `tag=` and `previous=` lines for $GITHUB_OUTPUT. The prod-X.Y.Z tags are the record of what
was released: each one's message has a `Codename: <flower>` line, so a name is never used twice. When HEAD is a
release already, prints that one, so a run that failed after pushing the tag can be repeated.
"""

import argparse
import re
import subprocess
import sys
from pathlib import Path

# Picked in this order. Add names freely; don't remove one that a release used.
FLOWERS = """
Acacia Allium Alyssum Amaranth Amaryllis Anemone Aster Azalea Begonia Bellflower Bluebell Buttercup Calendula Camellia
Campion Carnation Celandine Chrysanthemum Clematis Columbine Cornflower Cosmos Crocus Cyclamen Daffodil Dahlia Daisy
Delphinium Edelweiss Forsythia Foxglove Freesia Fuchsia Gardenia Gentian Geranium Gladiolus Heather Heliotrope Hellebore
Hibiscus Hollyhock Honeysuckle Hyacinth Hydrangea Iris Jasmine Jonquil Larkspur Lavender Lilac Lily Lobelia Lotus Lupine
Magnolia Marigold Mimosa Narcissus Nasturtium Nigella Oleander Orchid Pansy Peony Periwinkle Petunia Phlox Plumeria
Poinsettia Poppy Primrose Protea Ranunculus Rhododendron Rose Safflower Snapdragon Snowdrop Speedwell Sunflower Thistle
Tuberose Tulip Verbena Viburnum Viola Violet Wallflower Wisteria Yarrow Zinnia
""".split()

VERSION = re.compile(r"(\d+)\.(\d+)\.(\d+)")


def parse_version(text):
    match = VERSION.fullmatch(text)
    if not match:
        raise ValueError(f"not an X.Y.Z version: {text}")
    return tuple(int(part) for part in match.groups())


def codename_of(message):
    match = re.search(r"^Codename:[ \t]*(\S.*?)[ \t]*$", message, re.MULTILINE)
    return match.group(1) if match else ""


def next_version(project, released, requested=""):
    """The requested version, or the next minor one. The version in CMakeLists.txt wins when it is ahead of that."""
    last = max(released, default=None)
    if requested:
        version = parse_version(requested)
        if last and version <= last:
            raise ValueError(f"{requested} is not newer than the last release, {'.'.join(map(str, last))}")
    elif last:
        version = max(project, (last[0], last[1] + 1, 0))
    else:
        version = project
    return ".".join(map(str, version))


def pick_codename(used, requested=""):
    taken = {name.lower() for name in used}
    if requested:
        flower = next((f for f in FLOWERS if f.lower() == requested.lower()), None)
        if not flower:
            raise ValueError(f"{requested} is not in the list of flowers in scripts/release_plan.py")
        if flower.lower() in taken:
            raise ValueError(f"{flower} was used by an earlier release")
        return flower
    flower = next((f for f in FLOWERS if f.lower() not in taken), None)
    if not flower:
        raise ValueError("every flower is used: add more to scripts/release_plan.py")
    return flower


def git(*args):
    return subprocess.run(["git", *args], check=True, capture_output=True, text=True).stdout


def released_tags(*args):
    """{version: codename} of the prod-X.Y.Z tags."""
    releases = {}
    for tag in git("tag", "--list", "prod-*", *args).split():
        if VERSION.fullmatch(tag[len("prod-") :]):
            message = git("for-each-ref", f"refs/tags/{tag}", "--format=%(contents)")
            releases[parse_version(tag[len("prod-") :])] = codename_of(message)
    return releases


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--version", default="", help="X.Y.Z; empty picks the next minor version")
    parser.add_argument("--codename", default="", help="a flower from the list; empty picks the next unused one")
    args = parser.parse_args()

    releases = released_tags()
    here = released_tags("--points-at", "HEAD")
    try:
        if here:
            newest = max(here)
            version, codename = ".".join(map(str, newest)), here[newest]
        else:
            cmake = (Path(__file__).resolve().parent.parent / "CMakeLists.txt").read_text(encoding="utf-8")
            project = parse_version(re.search(r'project\("Cockatrice" VERSION ([\d.]+)\)', cmake).group(1))
            version = next_version(project, releases, args.version.strip())
            codename = pick_codename(releases.values(), args.codename.strip())
    except ValueError as error:
        sys.exit(f"error: {error}")
    earlier = [v for v in releases if v < parse_version(version)]
    previous = "prod-" + ".".join(map(str, max(earlier))) if earlier else ""
    print(f"version={version}\ncodename={codename}\ntag=prod-{version}\nprevious={previous}")


if __name__ == "__main__":
    main()
