#include "server_pack_collation.h"

#include <QRandomGenerator>
#include <random>

namespace
{
/** The collation's own stream: std::mt19937_64 is portable, so one seed opens the same packs anywhere. */
class PackRng
{
public:
    explicit PackRng(quint64 seed) : engine(seed)
    {
    }

    quint64 next()
    {
        return engine();
    }

    /** A value in [0, bound); modulo bias is irrelevant at sheet sizes. */
    int below(int bound)
    {
        return bound <= 1 ? 0 : static_cast<int>(next() % static_cast<quint64>(bound));
    }

private:
    std::mt19937_64 engine;
};

const PackRecipeVariant *pickVariant(const PackBoosterRecipe &recipe, PackRng &rng)
{
    int roll = rng.below(recipe.totalWeight);
    for (const PackRecipeVariant &variant : recipe.variants) {
        if (roll < variant.weight) {
            return &variant;
        }
        roll -= variant.weight;
    }
    return &recipe.variants.last();
}

PrereleasePoolCard toPoolCard(const PackRecipeCard &card, bool foil)
{
    PrereleasePoolCard out;
    out.set_name(card.name.toStdString());
    out.set_set(card.set.toStdString());
    out.set_collector_number(card.number.toStdString());
    if (!card.providerId.isEmpty()) {
        out.set_provider_id(card.providerId.toStdString());
    }
    out.set_count(1);
    out.set_foil(foil);
    return out;
}

/** One pack: roll a variant, then take its picks from each sheet without repeating a card. */
QList<PrereleasePoolCard> openPack(const PackSetRecipes &set, const PackBoosterRecipe &recipe, PackRng &rng)
{
    const PackRecipeVariant *variant = pickVariant(recipe, rng);
    QList<PrereleasePoolCard> out;
    for (auto picks = variant->picks.constBegin(); picks != variant->picks.constEnd(); ++picks) {
        const auto sheetIt = recipe.sheets.constFind(picks.key());
        if (sheetIt == recipe.sheets.constEnd()) {
            continue;
        }
        const PackRecipeSheet &sheet = sheetIt.value();
        QList<int> remaining; // positions into sheet.cards still available in this pack
        remaining.reserve(sheet.cards.size());
        for (int i = 0; i < sheet.cards.size(); ++i) {
            remaining.append(i);
        }
        int remainingWeight = sheet.totalWeight;
        for (int take = 0; take < picks.value(); ++take) {
            if (remaining.isEmpty()) {
                // More picks than distinct cards: start over, allowing repeats.
                for (int i = 0; i < sheet.cards.size(); ++i) {
                    remaining.append(i);
                }
                remainingWeight = sheet.totalWeight;
            }
            int roll = rng.below(remainingWeight);
            int position = 0;
            while (position < remaining.size() - 1 && roll >= sheet.cards[remaining[position]].weight) {
                roll -= sheet.cards[remaining[position]].weight;
                ++position;
            }
            const PackRecipeSheetCard &chosen = sheet.cards[remaining[position]];
            remaining.removeAt(position);
            remainingWeight -= chosen.weight;
            out.append(toPoolCard(set.cards[chosen.cardIndex], sheet.foil));
        }
    }
    return out;
}

void noBooster(QString *error, const QString &setCode, const QString &kind)
{
    if (error) {
        *error = QStringLiteral("set %1 has no %2 booster").arg(setCode, kind);
    }
}
} // namespace

Server_PackCollation::Server_PackCollation(const Server_PackRecipes &recipes) : recipes(recipes)
{
}

quint64 Server_PackCollation::randomSeed()
{
    return QRandomGenerator::system()->generate64();
}

QString Server_PackCollation::limitedBooster(const QString &setCode) const
{
    const PackSetRecipes *set = recipes.set(setCode);
    if (!set) {
        return {};
    }
    if (set->boosters.contains(QStringLiteral("play"))) {
        return QStringLiteral("play");
    }
    if (set->boosters.contains(QStringLiteral("draft"))) {
        return QStringLiteral("draft");
    }
    return {};
}

QList<QList<PrereleasePoolCard>>
Server_PackCollation::openFromBooster(const QString &setCode, const QString &boosterName, int count, quint64 seed) const
{
    const PackSetRecipes *set = recipes.set(setCode);
    const PackBoosterRecipe &recipe = set->boosters[boosterName];
    PackRng rng(seed);
    QList<QList<PrereleasePoolCard>> packs;
    for (int i = 0; i < count; ++i) {
        packs.append(openPack(*set, recipe, rng));
    }
    return packs;
}

QList<QList<PrereleasePoolCard>>
Server_PackCollation::openPacks(const QString &setCode, int count, quint64 seed, QString *error) const
{
    const QString boosterName = limitedBooster(setCode);
    if (boosterName.isEmpty()) {
        noBooster(error, setCode, QStringLiteral("limited"));
        return {};
    }
    return openFromBooster(setCode, boosterName, count, seed);
}

QList<QList<PrereleasePoolCard>>
Server_PackCollation::openCommanderPacks(const QString &setCode, int count, quint64 seed, QString *error) const
{
    const PackSetRecipes *set = recipes.set(setCode);
    if (!set || !set->boosters.contains(QStringLiteral("commander"))) {
        noBooster(error, setCode, QStringLiteral("Commander"));
        return {};
    }
    return openFromBooster(setCode, QStringLiteral("commander"), count, seed);
}

QList<PrereleasePoolCard>
Server_PackCollation::openKit(const QString &setCode, quint64 seed, int packs, QString *error) const
{
    const PackSetRecipes *set = recipes.set(setCode);
    if (!set) {
        noBooster(error, setCode, QStringLiteral("limited"));
        return {};
    }
    const QString boosterName = limitedBooster(setCode);
    if (boosterName.isEmpty()) {
        noBooster(error, setCode, QStringLiteral("limited"));
        return {};
    }
    PackRng rng(seed);
    QList<PrereleasePoolCard> kit;
    const PackBoosterRecipe &main = set->boosters[boosterName];
    for (int i = 0; i < packs; ++i) {
        kit.append(openPack(*set, main, rng));
    }
    const auto extras = set->boosters.constFind(QStringLiteral("prerelease"));
    if (extras != set->boosters.constEnd()) {
        kit.append(openPack(*set, extras.value(), rng));
    }
    return kit;
}
