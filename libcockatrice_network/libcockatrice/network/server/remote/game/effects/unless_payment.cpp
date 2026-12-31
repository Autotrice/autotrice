#include "../effect_support_board_eval.h"
#include "../effect_support_identity.h"
#include "../effect_support_utils.h"
#include "resolve_internal.h"

using namespace resolveinternal;

namespace resolveinternal
{

/// #2351: the answer keys of the re-ask after a "pay" the server couldn't take. They name the unless question (its
/// place in the resolve) and the payer, so a stored re-ask answer is only ever read as that question's re-ask, never
/// another unless cost's or another payer's.
QString unlessRetryKey(bool pay, int question, int payerId)
{
    return QStringLiteral("%1-again:%2:%3")
        .arg(pay ? QStringLiteral("pay") : QStringLiteral("decline"))
        .arg(question)
        .arg(payerId);
}

/// What an accepted UnlessCost$ takes from @p pool. Empty when the server can't choose (a hybrid, Phyrexian or snow
/// shard, or a life payment): the caller falls back to unlessChosenSpend or asks again, never takes the effect for
/// free.
rules::ManaPool
unlessPayment(const rules::Cost &cost, const rules::ManaPool &pool, const rules::ManaConversion &conversion)
{
    const rules::PaymentPlan plan = rules::planPayment(cost, pool, 0, {}, conversion);
    if (plan.status == rules::PaymentPlan::Forced) {
        return plan.payment.spend;
    }
    if (plan.status == rules::PaymentPlan::NeedsChoice && cost.mana.genericAmount() == cost.mana.manaValue() &&
        cost.mana.genericAmount() <= pool.total()) {
        // Generic mana only: any mana pays it, colourless first.
        rules::ManaPool spend;
        int left = cost.mana.genericAmount();
        const int order[] = {5, 0, 1, 2, 3, 4};
        for (int i : order) {
            const int take = qMin(left, pool.at(i));
            spend.at(i) = take;
            left -= take;
        }
        return spend;
    }
    return {};
}

/// True when @p pool can pay every reading of @p cost's mana (#2351). A total-against-mana-value check is wrong
/// both ways: a twobrid shard is one mana of its colour, and mana that can't pay a coloured shard still adds to the
/// total. Only the mana is judged (the other parts are judged on their own), an unannounced X counts as none, and a
/// Phyrexian shard needs its colour.
bool unlessManaCovers(const rules::Cost &cost, const rules::ManaPool &pool, const rules::ManaConversion &conversion)
{
    rules::Cost mana;
    mana.empty = false;
    for (const rules::ManaShard &shard : cost.mana.shards) {
        if (shard.kind == rules::ManaShard::Phyrexian) {
            // The server never pays the life, so only the colour can pay it here.
            rules::ManaShard colour = shard;
            colour.kind = shard.colors.size() == 1 ? rules::ManaShard::Colored : rules::ManaShard::Hybrid;
            mana.mana.shards.append(colour);
        } else if (shard.kind != rules::ManaShard::X) {
            mana.mana.shards.append(shard);
        }
    }
    return rules::planPayment(mana, pool, 0, {}, conversion).status != rules::PaymentPlan::Insufficient;
}

} // namespace resolveinternal

namespace
{

/// True when no reading of @p cost's mana is payable from @p pool (#2351). The inverse of unlessManaCovers.
bool unlessManaShort(const rules::Cost &cost, const rules::ManaPool &pool, const rules::ManaConversion &conversion)
{
    return !unlessManaCovers(cost, pool, conversion);
}

} // namespace

namespace resolveinternal
{

/// #4238: whether @p payer might still pay a short mana pool while asked. A permanent can make mana if it is untapped
/// and has a mana ability the server knows or cannot read, or if it is tapped but has a mana ability that does not
/// tap it (a sacrificed Eldrazi Spawn, for example). A non-empty hand also counts: asking whenever the hand is not
/// empty keeps the question from revealing which card they hold (Elvish Spirit Guide can pay from hand).
bool unlessPayerMightPayMana(const Server_Player *payer, const rules::CardScriptLibrary &library)
{
    const Server_CardZone *hand = payer->getZones().value(ZoneNames::HAND, nullptr);
    if (hand && !hand->getCards().isEmpty()) {
        return true;
    }
    for (const Server_Card *each : serverrules::permanentsOf(payer)) {
        if (each->getFaceDown()) {
            if (!each->getTapped()) {
                return true; // can't tell what an untapped face-down permanent could do
            }
            continue; // a tapped face-down permanent has no abilities (CR 708.2)
        }
        const rules::CardFacts facts = serverrules::factsOf(library, each, true);
        if (each->getTapped()) {
            if (!facts.manaFactsKnown) {
                return true; // can't tell whether a non-tap ability could still make mana
            }
            const serverrules::FaceChoice chosen = serverrules::chooseFace(library, each);
            if (!chosen) {
                return true;
            }
            const rules::CardFace &face = chosen.script->faces[chosen.face];
            for (const rules::ManaAbility &ability : rules::manaAbilities(face)) {
                if (!ability.taps || ability.untaps) {
                    return true; // e.g. Eldrazi Spawn: sacrifice this permanent for mana while tapped
                }
            }
            continue;
        }
        if (!facts.manaFactsKnown || facts.hasManaAbility || !facts.producedMana.isEmpty()) {
            return true;
        }
    }
    return false;
}

/// True only when @p cost's mana is short from @p pool and nothing @p payer controls could still produce mana for it.
bool unlessManaUnpayable(const rules::Cost &cost,
                         const Server_Player *payer,
                         const rules::ManaPool &pool,
                         const rules::ManaConversion &conversion,
                         const rules::CardScriptLibrary &library)
{
    return unlessManaShort(cost, pool, conversion) && !unlessPayerMightPayMana(payer, library);
}

/// The mana a payable cost takes when the plan leaves the generic part open: several types could pay it, so
/// planPayment says NeedsChoice and chooses nothing. The fixed shards are paid first, from mana that may pay them, and
/// generic from what is left (colourless first). Empty when no such reading pays @p cost.
rules::ManaPool
unlessChosenSpend(const rules::Cost &cost, const rules::ManaPool &pool, const rules::ManaConversion &conversion)
{
    rules::ManaPool rest = pool;
    rules::ManaPool spend;
    int generic = 0;
    // #2351: the fixed shards are paid first, then the ones with a choice (hybrid, twobrid, Phyrexian), so a choice
    // never takes the mana a fixed shard needs.
    QList<const rules::ManaShard *> choices;
    for (const rules::ManaShard &shard : cost.mana.shards) {
        if (shard.kind == rules::ManaShard::Generic) {
            generic += shard.generic;
            continue;
        }
        if (shard.kind == rules::ManaShard::X) {
            continue; // no X is left: the caller priced it (Cost::withX)
        }
        const bool fixed = shard.kind == rules::ManaShard::Colored || shard.kind == rules::ManaShard::Colorless;
        const bool either = shard.kind == rules::ManaShard::Hybrid || shard.kind == rules::ManaShard::TwoBrid ||
                            shard.kind == rules::ManaShard::Phyrexian;
        if ((!fixed && !either) || shard.colors.isEmpty()) {
            return {}; // snow: which mana is snow isn't known here
        }
        if (either) {
            choices.append(&shard);
            continue;
        }
        const int want = rules::ManaPool::indexOf(shard.colors.at(0));
        int take = -1;
        if (want >= 0 && rest.at(want) > 0 && conversion.pays(want, want)) {
            take = want;
        }
        for (int i = 0; take < 0 && want >= 0 && i < rules::ManaPool::TypeCount; ++i) {
            if (rest.at(i) > 0 && conversion.pays(i, want)) {
                take = i;
            }
        }
        if (take < 0) {
            return {};
        }
        --rest.at(take);
        ++spend.at(take);
    }
    // The generic part from what is left (colourless first), then the whole spend checked against the cost.
    const auto finish = [&](rules::ManaPool left, rules::ManaPool taken, int owed) -> rules::ManaPool {
        const int order[] = {5, 0, 1, 2, 3, 4}; // colourless first, then WUBRG
        for (const int i : order) {
            const int take = qMin(owed, left.at(i));
            left.at(i) -= take;
            taken.at(i) += take;
            owed -= take;
        }
        rules::PaymentChoice chosen;
        chosen.spend = taken;
        chosen.life = 0;
        if (owed > 0 || !rules::checkPayment(cost, pool, chosen, conversion).isEmpty()) {
            return {};
        }
        return taken;
    };
    // Each choice shard tries its readings in turn, backtracking when a later shard or the generic part can't be
    // paid, so one shard's pick never strands another's (W/U W/B with W and U floating). A hybrid shard reads as
    // each of its colours, paid by that colour first and then by mana that converts to it; a twobrid one also as two
    // generic; a Phyrexian one only as its colour (the server never takes the life: that stays the payer's to pay).
    // The search is capped, so a long hybrid cost can't stall the resolve; past the cap the caller asks again.
    int budget = 20000;
    std::function<rules::ManaPool(int, rules::ManaPool &, rules::ManaPool &, int)> pick =
        [&](int at, rules::ManaPool &left, rules::ManaPool &taken, int owed) -> rules::ManaPool {
        if (--budget < 0) {
            return {}; // every step counts, dead ends included
        }
        if (at == choices.size()) {
            return finish(left, taken, owed);
        }
        const rules::ManaShard &shard = *choices.at(at);
        for (const QChar letter : shard.colors) {
            const int want = rules::ManaPool::indexOf(letter);
            if (want < 0) {
                continue;
            }
            for (int k = -1; k < rules::ManaPool::TypeCount && budget >= 0; ++k) {
                const int i = k < 0 ? want : k; // the colour itself first
                if ((k >= 0 && i == want) || left.at(i) <= 0 || !conversion.pays(i, want)) {
                    continue;
                }
                --left.at(i);
                ++taken.at(i);
                const rules::ManaPool found = pick(at + 1, left, taken, owed);
                ++left.at(i);
                --taken.at(i);
                if (!found.isEmpty()) {
                    return found;
                }
            }
        }
        if (shard.kind == rules::ManaShard::TwoBrid && budget >= 0) {
            return pick(at + 1, left, taken, owed + 2);
        }
        return {};
    };
    return pick(0, rest, spend, generic);
}

/// The ways @p payer may spend mana as though it were another kind on an unless cost or ward (MANA-CONVERT).
rules::ManaConversion unlessConv(Server_Player *payer, const rules::CardScriptLibrary &library)
{
    return CostPayer::unlessConversion(payer->getGame(), &library, payer);
}

} // namespace resolveinternal

namespace
{

/// The mana cost @p card has now, for a cost priced from it ("pay its mana cost"). `noCost` when it has none (CR 118.6:
/// it can't be paid): a face-down object, whose hidden face is not read (CR 708.2a), a copy made without one, a face
/// with no `ManaCost:`. Nothing when the card is gone or its cost can't be read. A card an earlier link of the resolve
/// puts onto the battlefield is read as what it will be there (@p planned): a Clone has the copied creature's cost.
std::optional<rules::ManaCost>
manaCostToPrice(const rules::CardScriptLibrary &library, const Server_Card *card, const RememberedCards *planned)
{
    if (!card) {
        return std::nullopt;
    }
    rules::ManaCost none;
    none.noCost = true;
    const bool asEntered = planned && planned->enteringManaCosts.contains(card);
    if (!asEntered && (card->getFaceDown() || card->getCopyMods().noManaCost)) {
        return none;
    }
    QStringList costs;
    if (asEntered) {
        const std::optional<QString> entered = planned->enteringManaCosts.value(card);
        if (!entered) {
            return std::nullopt;
        }
        costs.append(*entered);
    } else if (card->getUnlockedDoors().size() > 1) {
        // CR 709.5: a Room with both doors unlocked has the mana costs of both halves.
        const auto lookup = library.find(card->getName()); // a copy records no doors
        for (const QString &door : card->getUnlockedDoors()) {
            const int half = lookup ? lookup.script->faceIndex(door) : -1;
            if (half < 0) {
                return std::nullopt;
            }
            costs.append(lookup.script->faces[half].manaCost);
        }
    } else {
        const rules::CardFace *face = serverrules::printedFaceOf(library, card);
        if (!face) {
            return std::nullopt;
        }
        if (planned && planned->enteringBattlefield.contains(card) && rules::EtbCopySpec::parse(*face).present) {
            return std::nullopt; // it enters by a link that asks what to copy only once it is there
        }
        costs.append(face->manaCost);
    }
    const rules::ManaCost printed = rules::ManaCost::parse(costs.join(QLatin1Char(' ')));
    if (printed.noCost || (printed.valid && printed.isEmpty())) {
        return none;
    }
    return printed.valid ? std::optional<rules::ManaCost>(printed) : std::nullopt;
}

} // namespace

namespace resolveinternal
{

/// UNLESS-VARIABLE-MANA: what the payer owes for @p unless, with the text the prompt shows. A literal cost is
/// @p literalText as written; a variable one is the generic mana its SVar works out to now. Returns false when that
/// amount can't be known (a manual cast that charged no X). @p free is set when the amount is zero or less: nothing
/// is owed, so the payer has paid. @p unpayable is set when the cost is priced from a card with no mana cost. A cost
/// priced from a card comes back as plain mana: @p cost and @p text no longer name the part it was priced from, so
/// every payer pays it like a printed mana cost. @p hiddenPrice is set when that card is hidden from the other players,
/// who must not read its cost in the prompt.
bool unlessOwed(const rules::UnlessSpec &unless,
                const QString &literalText,
                const EffectPlanContext &ctx,
                rules::Cost &cost,
                QString &text,
                bool &free,
                int times,
                bool *unpayable,
                bool *hiddenPrice)
{
    free = false;
    if (hiddenPrice) {
        *hiddenPrice = false;
    }
    if (unpayable) {
        *unpayable = false;
    }
    if (!unless.perCounter.isEmpty() && !unless.hasPart) {
        // KW-CUMULATIVE-UPKEEP: the literal mana cost is owed once per counter (@p times, worked out by the caller).
        free = times <= 0;
        cost = rules::Cost().plus(unless.cost, qMax(0, times));
        text = QStringLiteral("%1 x%2").arg(literalText).arg(qMax(0, times));
        return true;
    }
    if (!unless.variable) {
        // t8-077: a per-counter cost repeats the whole cost, mana included. The caller already multiplied the
        // part's amount, so the mana is multiplied here; none of it is owed when there are no counters.
        cost = unless.perCounter.isEmpty() ? unless.cost : rules::Cost().plus(unless.cost, qMax(0, times));
        if (!unless.perCounter.isEmpty()) {
            free = times <= 0;
        }
        if (unless.manaX) {
            // t6-cost-trigger: an X shard in the trigger's own cost is the announced X, stored on the card by the
            // X prompt above; price the mana with it.
            cost = cost.withX(ctx.spell ? qMax(0, ctx.spell->getXPaid()) : 0);
        }
        if (unless.manaTimes) {
            // t8-721: `Mana<..\NumTimes>` with `Announce$ NumTimes`: the announced count is stored as the paid X by
            // the prompt above; the unit cost is owed that many times (none when the payer announced zero).
            const int announced = ctx.spell ? qMax(0, ctx.spell->getXPaid()) : 0;
            cost = rules::Cost().plus(unless.cost, announced);
            free = announced <= 0;
        }
        // t8-318: `DefinedCost_Self` is the source permanent's own mana cost ("pay its mana cost"), read now from
        // the card that bears the cost. t8-321: the chosen card, the remembered card (less {N}) and the triggering
        // spell are priced the same way, from the card the part's Defined$ word names.
        bool ownManaCost = false;
        bool namedNothing = false;
        for (const rules::CostPart &each : unless.allParts()) {
            const std::optional<rules::DefinedCostSource> priced = rules::definedCostSource(each.kind);
            if (!priced) {
                continue;
            }
            ownManaCost = true;
            const Server_Card *priceCard = nullptr;
            if (priced->defined == QLatin1String("Self")) {
                priceCard = ctx.sourcePermanent;
                if (!priceCard && ctx.spell && ctx.spell->isOfferedTrigger() &&
                    effectsupport::offeredSourceState(ctx.spell) == effectsupport::ObjectState::Gone) {
                    // CR 608.2h: the source left while its cost was being asked; read its printed cost as it last was.
                    priceCard = ctx.spell->getOfferedTriggerSource();
                }
            } else if (priced->defined == QLatin1String("TriggeredSpellAbility")) {
                priceCard = ctx.triggeredSpell;
            } else if (ctx.library && ctx.remembered) {
                // The one card an earlier link chose or remembered. The link is planned late (a late link record), once
                // those links are, so the card is known here. Several can't be priced as one cost; none leaves nothing
                // for the effect to act on, so nothing is owed.
                QList<EffectTarget> named;
                const QString refusal =
                    definedresolver::resolveCardsAnywhere(rules::DefinedSpec::parse(priced->defined), ctx, named);
                if (!refusal.isEmpty() || named.size() > 1) {
                    return false;
                }
                if (named.isEmpty()) {
                    namedNothing = true;
                    continue;
                }
                priceCard = named.first().card;
            }
            const std::optional<rules::ManaCost> printed =
                ctx.library ? manaCostToPrice(*ctx.library, priceCard, ctx.remembered) : std::nullopt;
            if (!printed || (printed->noCost && !unpayable)) {
                return false; // the card that prices the cost is gone or not one card: it can't be read
            }
            if (printed->noCost) {
                *unpayable = true; // CR 118.6: no cost to pay, so the payer can't pay: it counts as declined
                return true;
            }
            if (hiddenPrice && !effectsupport::isPublicCard(priceCard)) {
                *hiddenPrice = true;
            }
            int reduce = priced->reduce;
            for (rules::ManaShard shard : printed->shards) {
                if (shard.kind == rules::ManaShard::X) {
                    // CR 107.3a / 202.3e: an X shard counts 0 off the stack or battlefield, but a spell on the stack
                    // counts the X its caster chose.
                    int x = 0;
                    if (priced->defined == QLatin1String("TriggeredSpellAbility")) {
                        x = priceCard->getXPaid();
                        if (x < 0) {
                            return false; // no X was chosen for it: what is owed can't be read
                        }
                    }
                    if (x <= 0) {
                        continue;
                    }
                    shard.kind = rules::ManaShard::Generic;
                    shard.generic = x;
                    shard.text = QString::number(x);
                }
                if (shard.kind == rules::ManaShard::Generic && reduce > 0) {
                    const int taken = qMin(reduce, shard.generic);
                    reduce -= taken;
                    shard.generic -= taken;
                    shard.text = QString::number(shard.generic);
                    if (shard.generic <= 0) {
                        continue;
                    }
                }
                cost.mana.shards.append(shard);
            }
            if (reduce > 0 && printed->count(rules::ManaShard::TwoBrid) > 0) {
                // CR 107.4e, 118.7a: a {2/W} the payer reads as {2} is generic mana the rest of the reduction takes
                // from. The cost can't hold that choice, so it is refused rather than charged in full.
                return false;
            }
        }
        if (namedNothing && cost.mana.shards.isEmpty() && !unless.hasMana) {
            free = true; // the card the cost prices is not there: the effect has nothing to act on, nothing is owed
        }
        if (ownManaCost) {
            // Priced: only the mana is left to pay here. The word it was priced from is no part anyone can pay (the
            // payment planner refuses it), and the other parts are paid through paymentLinks().
            cost.parts.clear();
            cost.unknownTokens.clear();
            cost.empty = false;
        }
        text = literalText;
        if (unless.hasPart) {
            // G9c: the mana (when the cost has some) and every part, as one cost.
            QStringList pieces;
            const QList<rules::ManaShard> shards =
                ownManaCost || unless.hasMana ? cost.mana.shards : QList<rules::ManaShard>();
            for (const rules::ManaShard &shard : shards) {
                pieces.append(QStringLiteral("{%1}").arg(shard.text));
            }
            if (ownManaCost && !namedNothing && pieces.isEmpty()) {
                pieces.append(QStringLiteral("{0}")); // reduced to nothing, or only an X: still a cost to say yes to
            }
            const QString mana = pieces.join(QString());
            QStringList words;
            for (const rules::CostPart &each : unless.allParts()) {
                if (!mana.isEmpty() && rules::definedCostSource(each.kind)) {
                    continue; // the mana says it
                }
                rules::UnlessSpec one;
                one.hasPart = true;
                one.part = each;
                if (const QString word = one.partText(); !word.isEmpty()) {
                    words.append(word);
                }
            }
            const QString parts = words.join(QStringLiteral(", "));
            text = mana.isEmpty() ? parts : parts.isEmpty() ? mana : mana + QStringLiteral(", ") + parts;
        }
        return true;
    }
    int amount = 0;
    if (!effectsupport::evalAmount(unless.amountText, ctx, &amount)) {
        return false;
    }
    free = amount <= 0;
    cost = rules::Cost::parse(QString::number(qMax(0, amount)));
    text = QStringLiteral("{%1}").arg(qMax(0, amount));
    return true;
}

/// t8-318: a part priced from the board when the cost is planned (`DefinedCost_Self`: the source's own mana cost)
/// has no effect link but still owes mana, so the payer is asked like a mana-only cost.
bool unlessPricesOwnMana(const rules::UnlessSpec &unless)
{
    for (const rules::CostPart &each : unless.allParts()) {
        if (rules::definedCostSource(each.kind)) {
            return true;
        }
    }
    return false;
}

} // namespace resolveinternal
