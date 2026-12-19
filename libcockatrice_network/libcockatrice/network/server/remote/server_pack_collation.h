/** @file server_pack_collation.h
 *  @brief Opens sealed kits and draft packs on the server (server-owned packs).
 *  @ingroup Server
 */

#ifndef SERVER_PACK_COLLATION_H
#define SERVER_PACK_COLLATION_H

#include "server_pack_recipes.h"

#include <QList>
#include <QString>
#include <libcockatrice/protocol/pb/command_prerelease_pool.pb.h>

/**
 * @brief Opens packs from Server_PackRecipes.
 *
 * Collation is deterministic for a seed, so a disputed pool can be reproduced from (set, seed);
 * the server stores the seed with the pool. Picks within one sheet of one pack are without
 * replacement (a pack does not repeat a card from the same sheet), and foil sheets draw
 * independently of the non-foil ones.
 */
class Server_PackCollation
{
public:
    explicit Server_PackCollation(const Server_PackRecipes &recipes);

    /** A fresh seed from the system RNG. */
    static quint64 randomSeed();

    /** The booster the limited modes open for @p setCode: "play" when the set has one, else "draft". */
    QString limitedBooster(const QString &setCode) const;

    /**
     * @p count packs from @p setCode's limited booster.
     * Empty with @p error set when the set or its booster is unknown.
     */
    QList<QList<PrereleasePoolCard>>
    openPacks(const QString &setCode, int count, quint64 seed, QString *error = nullptr) const;

    /**
     * A prerelease kit: @p packs packs plus the set's prerelease extras (promo and friends) when its
     * recipe has them. Empty with @p error set when the set or its limited booster is unknown.
     */
    QList<PrereleasePoolCard>
    openKit(const QString &setCode, quint64 seed, int packs = 6, QString *error = nullptr) const;

private:
    const Server_PackRecipes &recipes;
};

#endif // SERVER_PACK_COLLATION_H
