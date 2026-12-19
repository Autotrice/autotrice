#!/usr/bin/env python3
"""Generate servatrice pack recipes from MTGJSON.

Reads MTGJSON v5 CSV exports and writes one JSON recipe per set to the output
directory. The server collates sealed kits and draft packs from these files
instead of trusting packs opened by clients.

Inputs (download from https://mtgjson.com/api/v5/csv/):
  sets.csv, setBoosterContents.csv, setBoosterContentWeights.csv,
  setBoosterSheets.csv, setBoosterSheetCards.csv, cards.csv, cardIdentifiers.csv

Only the booster names the limited modes use are kept: play, draft and
prerelease. A set's kit opens its play booster (or draft for older sets) six
times plus one card from its prerelease booster when MTGJSON has one.
"""

import argparse
import csv
import json
import os
import sys
from collections import defaultdict

LIMITED_BOOSTERS = ("play", "draft")
PRERELEASE_BOOSTER = "prerelease"
KEPT_BOOSTERS = LIMITED_BOOSTERS + (PRERELEASE_BOOSTER,)

# Windows refuses file names like CON.json, and Conflux is a real set code.
WINDOWS_RESERVED = {"CON", "PRN", "AUX", "NUL", *(f"COM{i}" for i in range(1, 10)), *(f"LPT{i}" for i in range(1, 10))}


def file_stem(set_code):
    return set_code + "_" if set_code.upper() in WINDOWS_RESERVED else set_code


def read_rows(path, fields=None):
    with open(path, newline="", encoding="utf-8") as handle:
        reader = csv.DictReader(handle)
        for row in reader:
            yield {k: row.get(k) or "" for k in fields} if fields else row


def load_sets(path):
    sets = {}
    for row in read_rows(path, ("code", "name", "releaseDate", "type")):
        if row["code"]:
            sets[row["code"]] = row
    return sets


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", default=os.path.join(os.environ.get("TEMP", "/tmp"), "opencode", "mtgjson"),
                        help="directory holding the MTGJSON CSV exports")
    parser.add_argument("--out", required=True, help="output directory for <SET>.json files")
    parser.add_argument("--set-types", default="expansion,core,masters,draft_innovation",
                        help="comma separated MTGJSON set types to generate (default: the sets people draft)")
    args = parser.parse_args()

    def path(name):
        return os.path.join(args.source, name + ".csv")

    set_types = {t.strip() for t in args.set_types.split(",") if t.strip()}
    sets = load_sets(path("sets"))
    contents = list(read_rows(path("setBoosterContents"),
                              ("setCode", "boosterName", "boosterIndex", "sheetName", "sheetPicks")))
    weights = list(read_rows(path("setBoosterContentWeights"),
                             ("setCode", "boosterName", "boosterIndex", "boosterWeight")))
    sheets = list(read_rows(path("setBoosterSheets"),
                            ("setCode", "boosterName", "sheetName", "sheetIsFoil", "sheetHasBalanceColors",
                             "sheetTotalWeight")))
    sheet_cards = list(read_rows(path("setBoosterSheetCards"),
                                 ("setCode", "boosterName", "sheetName", "cardUuid", "cardWeight")))

    wanted_sets = {code for code, meta in sets.items() if meta["type"] in set_types}
    wanted = {f"{s}|{b}" for s in wanted_sets for b in KEPT_BOOSTERS}

    # Only the sheet cards of kept boosters.
    kept_sheet_cards = [row for row in sheet_cards if f"{row['setCode']}|{row['boosterName']}" in wanted]
    needed_uuids = {row["cardUuid"] for row in kept_sheet_cards}

    identities = {}
    for row in read_rows(path("cardIdentifiers"), ("uuid", "scryfallId")):
        if row["uuid"] in needed_uuids:
            identities[row["uuid"]] = row["scryfallId"]

    cards = {}
    for row in read_rows(path("cards"), ("uuid", "name", "setCode", "number", "side", "types", "supertypes")):
        uuid = row["uuid"]
        if uuid in needed_uuids and uuid not in cards:
            cards[uuid] = row

    missing = sorted(needed_uuids - cards.keys())
    if missing:
        sys.exit(f"{len(missing)} sheet cards have no entry in cards.csv, e.g. {missing[:5]}")

    by_booster = defaultdict(list)
    for row in contents:
        key = f"{row['setCode']}|{row['boosterName']}"
        if key in wanted:
            by_booster[key].append(row)
    weight_of = {(row["setCode"], row["boosterName"], row["boosterIndex"]): int(row["boosterWeight"])
                 for row in weights}
    sheet_meta = {(row["setCode"], row["boosterName"], row["sheetName"]): row for row in sheets}
    cards_of_sheet = defaultdict(list)
    for row in kept_sheet_cards:
        cards_of_sheet[(row["setCode"], row["boosterName"], row["sheetName"])].append(row)

    os.makedirs(args.out, exist_ok=True)
    written = 0
    total_cards = 0
    for set_code in sorted(wanted_sets):
        meta = sets[set_code]
        card_index = {}
        card_table = []

        def card_ref(uuid):
            if uuid not in card_index:
                card = cards[uuid]
                card_index[uuid] = len(card_table)
                card_table.append({
                    "name": card["name"],
                    "set": card["setCode"],
                    "number": card["number"],
                    "providerId": identities.get(uuid, ""),
                })
            return card_index[uuid]

        boosters = {}
        for booster_name in KEPT_BOOSTERS:
            rows = by_booster.get(f"{set_code}|{booster_name}")
            if not rows:
                continue
            variants = {}
            for row in rows:
                index = row["boosterIndex"]
                variant = variants.setdefault(
                    index, {"weight": weight_of.get((set_code, booster_name, index), 0), "picks": defaultdict(int)})
                variant["picks"][row["sheetName"]] += int(row["sheetPicks"])
            sheet_out = {}
            for sheet_name in sorted({name for v in variants.values() for name in v["picks"]}):
                sheet_rows = cards_of_sheet.get((set_code, booster_name, sheet_name), [])
                if not sheet_rows:
                    sys.exit(f"{set_code} {booster_name} sheet {sheet_name} has no cards")
                meta_row = sheet_meta.get((set_code, booster_name, sheet_name), {})
                sheet_out[sheet_name] = {
                    "foil": meta_row.get("sheetIsFoil") == "true",
                    "cards": [[card_ref(row["cardUuid"]), int(row["cardWeight"])] for row in sheet_rows],
                }
                total_cards += len(sheet_rows)
            variant_out = [
                {"weight": v["weight"], "picks": dict(sorted(v["picks"].items()))}
                for v in sorted(variants.values(), key=lambda v: (-v["weight"], sorted(v["picks"].items())))
                if v["weight"] > 0
            ]
            if variant_out:
                boosters[booster_name] = {"variants": variant_out, "sheets": sheet_out}
        # Commander draft/sealed: the real 20-card Commander draft booster where the set has one
        # (Commander Legends, Commander Masters, ...), else a synthetic 20-card pack from the set's
        # own sheets, with a guaranteed legendary creature when the set has one.
        limited = boosters.get("play") or boosters.get("draft")
        if limited:
            base = max(limited["variants"], key=lambda v: v["weight"])
            if sum(base["picks"].values()) >= 18:
                boosters["commander"] = limited
            else:
                legend_cards = sorted(
                    (uuid for uuid, card in cards.items()
                     if card["setCode"] == set_code
                     and "Legendary" in (card["supertypes"] or "")
                     and "Creature" in (card["types"] or "")),
                    key=lambda uuid: (cards[uuid]["number"], cards[uuid]["name"]))
                picks = dict(base["picks"])
                # Always 20 cards: the legend slot takes one when the set has a legendary creature.
                extra = 20 - sum(picks.values()) - (1 if legend_cards else 0)
                plain = sorted((name for name in picks if not limited["sheets"][name]["foil"]),
                               key=lambda name: -picks[name])
                if plain and extra > 0:
                    if len(plain) > 1:
                        picks[plain[1]] += 1
                        extra -= 1
                    picks[plain[0]] += extra
                commander_sheets = dict(limited["sheets"])
                if legend_cards:
                    commander_sheets["legend"] = {
                        "foil": False,
                        "cards": [[card_ref(uuid), 1] for uuid in legend_cards],
                    }
                    picks["legend"] = 1
                boosters["commander"] = {"variants": [{"weight": 1, "picks": picks}],
                                         "sheets": commander_sheets}
        if not boosters:
            continue
        document = {
            "code": set_code,
            "name": meta["name"],
            "releasedAt": meta["releaseDate"],
            "cards": card_table,
            "boosters": boosters,
        }
        with open(os.path.join(args.out, f"{file_stem(set_code)}.json"), "w", encoding="utf-8", newline="\n") as handle:
            json.dump(document, handle, separators=(",", ":"), sort_keys=True)
            handle.write("\n")
        written += 1

    print(f"wrote {written} set recipes ({total_cards} sheet cards) to {args.out}")


if __name__ == "__main__":
    main()
