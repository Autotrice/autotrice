/** @file server_pack_recipes.h
 *  @brief Per-set booster recipes the server collates packs from (server-owned packs).
 *  @ingroup Server
 */

#ifndef SERVER_PACK_RECIPES_H
#define SERVER_PACK_RECIPES_H

#include <QDate>
#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

/**
 * One card of a sheet. Name, set and number are what a PrereleasePoolCard carries and what the
 * server's deck check compares; the provider id is the client's card lookup key.
 */
struct PackRecipeCard
{
    QString name;
    QString set;
    QString number;
    QString providerId;
};

/** A card on a sheet with its print weight (cards can appear several times on a sheet). */
struct PackRecipeSheetCard
{
    int cardIndex = 0;
    /** Print-run weight: can run past 32 bits (FIN wildcard is over a trillion). */
    qint64 weight = 1;
};

/** One print sheet: the cards it holds and whether it is printed in foil. */
struct PackRecipeSheet
{
    bool foil = false;
    QList<PackRecipeSheetCard> cards;
    qint64 totalWeight = 0;
};

/** One pack configuration: a weight and how many cards it takes from each sheet. */
struct PackRecipeVariant
{
    int weight = 1;
    QMap<QString, int> picks;
};

/** Every configuration and sheet of one booster product (play, draft or prerelease). */
struct PackBoosterRecipe
{
    QList<PackRecipeVariant> variants;
    int totalWeight = 0;
    QHash<QString, PackRecipeSheet> sheets;
};

/** One set's recipes: its card table and its booster products by name. */
struct PackSetRecipes
{
    QString code;
    QString name;
    QDate releasedAt;
    QList<PackRecipeCard> cards;
    QHash<QString, PackBoosterRecipe> boosters;
};

/**
 * @brief The per-set booster recipes loaded from data/pack-recipes/<SET>.json.
 *
 * The files are generated from MTGJSON by tools/pack-recipes/make_pack_recipes.py. Loading is
 * plain JSON parsing; a malformed file is refused with an error and leaves the set unloaded.
 */
class Server_PackRecipes
{
public:
    /** Loads every <SET>.json in @p directory; a single bad file is an error, not a partial load. */
    bool loadDirectory(const QString &directory, QString *error = nullptr);
    /** Loads one set file; replaces any recipe already loaded for that set. */
    bool loadFile(const QString &path, QString *error = nullptr);

    bool hasSet(const QString &code) const;
    /** @p code's recipes, or nullptr. */
    const PackSetRecipes *set(const QString &code) const;
    QStringList setCodes() const;
    int setCount() const;

private:
    QHash<QString, PackSetRecipes> sets;
};

#endif // SERVER_PACK_RECIPES_H
