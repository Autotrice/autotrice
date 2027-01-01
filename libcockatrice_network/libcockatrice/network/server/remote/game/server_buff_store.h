#ifndef SERVER_BUFF_STORE_H
#define SERVER_BUFF_STORE_H

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QtGlobal>

class ServerInfo_EotSummary;
class Server_Game;
class Server_Card;
struct EndOfTurnBuff;

namespace effecthandlers::detail
{
/// The raw add (declared in effect_handler.h): the buff blocks and the undo restores only.
void addEotBuffs(Server_Game *game, const QList<EndOfTurnBuff> &buffs);
} // namespace effecthandlers::detail

/// #4657 slice 3: the until-end-of-turn buffs (Server_Game::RulesState keeps the data; this owns the methods).
class BuffStore
{
public:
    explicit BuffStore(Server_Game &_game) : game(_game)
    {
    }
    const QList<EndOfTurnBuff> &getEotBuffs() const;
    /// Points buffs whose token was made again by undo (same stable serial) at the new object's place.
    void rebindEndOfTurnBuffs() const;
    /// Takes @p remove away and puts @p add in its place, for a buff that changes (it moved to a new card id, a
    /// shield was used up in part). A new buff goes through effecthandlers::addBuffsWithUndo instead.
    void replaceEotBuffs(const QList<EndOfTurnBuff> &remove, const QList<EndOfTurnBuff> &add);
    /// Removes one buff per entry of @p buffs (the exact ones, as an undo needs).
    void removeEotBuffs(const QList<EndOfTurnBuff> &buffs);
    /// @p cardKey (the leaving card's identity) lets a granted leaves-the-battlefield trigger outlive the buff for the
    /// one command that moved the card (see departedTriggerBuffs).
    void pruneEotBuffsOf(int playerId, int cardId, Server_Card *card = nullptr);
    /// #3010: a buff that started on a spell stays with it as it resolves onto the battlefield (CR 400.7a), as that
    /// resolve is taken back to the stack, and as the spell changes controller there. holdStackBuffs is called with
    /// the place the card leaves, settleStackBuffs once it is in its new zone.
    void holdStackBuffs(int playerId, int cardId, Server_Card *card);
    void settleStackBuffs(Server_Card *card);
    /// A resolve undo puts the spell's rules state back, zone-change count included; its buffs are still its own.
    void restampStackBuffs(const Server_Card *card);
    /// Buffs that granted triggers to a card that just left a battlefield, by the card's identity: the leaver's
    /// "when this dies" is judged from them. Transient (cleared once the command's triggers are offered).
    const QList<QPair<quintptr, EndOfTurnBuff>> &getDepartedTriggerBuffs() const;
    void clearDepartedTriggerBuffs();
    /// PUMP-DURATIONS: whether the source of a `whileSource` buff still meets its condition.
    bool buffSourceHolds(const EndOfTurnBuff &buff) const;
    /// Total (power, toughness) the active buffs add to the card, and the keywords they grant it. The keyword list
    /// is what combat math should merge into the card's own keywords.
    void eotDeltaOf(int playerId, int cardId, int &power, int &toughness) const;
    QStringList eotKeywordsOf(int playerId, int cardId) const;
    /// PUMP-HIDDEN-KW: how many "power and toughness switched" buffs sit on the permanent (odd: switched, layer 7d).
    int eotPtSwitchesOf(int playerId, int cardId) const;
    /// ANIM-S1b: the base power and toughness the latest Animate buff on the card sets; false when none does.
    /// Only the sides a buff sets are written; @p bothSides (if given) tells whether power and toughness were both set.
    bool eotSetPtOf(int playerId, int cardId, int &power, int &toughness, bool *bothSides = nullptr) const;
    /// ANIM-S1b: the types Animate buffs add to the card.
    QStringList eotTypesOf(int playerId, int cardId) const;
    /// "+3/+3, Trample" for the card, or an empty string when no buff applies (ServerInfo_Card.eot_buffs).
    QString eotSummaryOf(int playerId, int cardId) const;
    /// web#856: the same, part by part (ServerInfo_Card.eot_summary); the string is written from it.
    void eotSummaryInfoOf(int playerId, int cardId, ServerInfo_EotSummary &out) const;
    static QString eotSummaryText(const ServerInfo_EotSummary &summary);
    /// ANIM-POLISH: runs the card's Animate type changes over @p types in the order they were made (layer 4: removals,
    /// then additions). Returns true when any buff changed the types.
    bool eotApplyTypes(int playerId, int cardId, QStringList &types) const;
    /// CONT-GRANTS-4: an Animate with `AddAllCreatureTypes$` is on the card (it counts as every creature type).
    bool eotAllCreatureTypesOf(int playerId, int cardId) const;
    /// ANIM-POLISH: runs the card's Animate colour changes over @p colors in order (layer 5). Returns true when any
    /// did.
    bool eotApplyColors(int playerId, int cardId, QStringList &colors, bool *overwrote = nullptr) const;
    /// Regeneration shields (EndOfTurnBuff::regenShield) on the card. A shield is consumed through
    /// effectsupport-style helpers in server_card_effects.cpp, and cleared with the other EOT buffs.
    int regenShieldsOf(int playerId, int cardId) const;
    /// REPL-S4: the damage the card's prevention shields (EndOfTurnBuff::preventAmount) would still prevent.
    /// CHOOSESOURCE-PREVENT: a shield tied to a chosen source counts when @p source is that source; with no @p source
    /// (damage whose source the caller doesn't know) it counts too, so a caller that only refuses on a shield still
    /// does.
    ///
    /// @p reflectOnly counts only the shields that redirect the damage (EndOfTurnBuff::preventReflect): a redirection
    /// effect still applies to damage that can't be prevented (CR 615.12), where a prevention shield does nothing.
    int preventShieldOf(int playerId, int cardId, const Server_Card *source = nullptr, bool reflectOnly = false) const;
    /// Whether @p buff stops damage dealt by @p source (a shield without a chosen source stops any).
    static bool preventShieldFrom(const EndOfTurnBuff &buff, const Server_Card *source);

private:
    friend void effecthandlers::detail::addEotBuffs(Server_Game *, const QList<EndOfTurnBuff> &);
    void addEotBuffs(const QList<EndOfTurnBuff> &buffs);
    Server_Game &game;
};

#endif
