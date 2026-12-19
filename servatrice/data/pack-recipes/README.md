# Pack recipes

Per-set booster recipes for server-owned packs (`Server_PackRecipes`, `Server_PackCollation`).
One `<SET>.json` per set, generated from MTGJSON by
`tools/pack-recipes/make_pack_recipes.py`; do not edit them by hand.

Each file holds the set's card table and, per booster (`play`, `draft`, `prerelease`), the pack
variants with their weights and the print sheets with per-card weights. The server opens sealed kits
(six packs from the set's limited booster plus the prerelease extras) and draft packs from this data,
so clients no longer decide what a pack contains.

`CON_.json` is Conflux: Windows refuses a file named `CON.json`, so reserved device names get a
trailing underscore. The set code is inside the file.

To refresh after a release:

```
python tools/pack-recipes/make_pack_recipes.py --out servatrice/data/pack-recipes
```

The script reads the MTGJSON CSV exports from `--source` (see its docstring).
