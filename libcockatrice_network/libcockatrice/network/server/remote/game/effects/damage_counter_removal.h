#ifndef EFFECTS_DAMAGE_COUNTER_REMOVAL_H
#define EFFECTS_DAMAGE_COUNTER_REMOVAL_H

#include "../server_prompt.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

class Server_Card;
class Server_Game;
class Server_Player;
class PlannedEffect;

namespace rules
{
class CardScriptLibrary;
}

/// F2-7: "If damage would be dealt to this, prevent that damage and remove a +1/+1 counter from it."
/// (ReplacementSpec::DamageCounterRemovalLine). One damage event is replaced once, however many sources it has
/// (CR 510.2, 614.5), so the event is judged as a whole before anything changes. Damage that can't be prevented is
/// dealt and the counters go all the same (CR 615.12).
namespace damagecounters
{

/// One source's damage to the creature, before any replacement, that nothing else stops entirely.
struct Hit
{
    const Server_Card *source = nullptr;
    int sourceControllerId = -1;
    int amount = 0;
    /// The damage can't be prevented (CR 615.12), e.g. a DealDamage with `NoPrevention$ True`: the line prevents
    /// nothing but its other effect still happens.
    bool unpreventable = false;
};

/// One prevention shield on the creature, for an event with several sources (Pay No Heed stops only the chosen one's).
struct Shield
{
    int left = 0;            ///< how much damage it still stops
    QSet<int> covers;        ///< the hits it can stop, by index; empty: every hit
    bool wholeEvent = false; ///< used up by the event, not by the amount: it stops @p left of each hit
    bool once = false;       ///< gone after the first hit it stops, whatever it had left
};

struct Outcome
{
    bool applies = false;   ///< the line replaces this event: what is left of its preventable damage is prevented
    bool useShield = false; ///< the creature's prevention shield stops what it can first
    int removed = 0;        ///< how many counters come off, once for the whole event
    QString counterType;    ///< `+1/+1`
    bool asking = false;    ///< the choice was not answered: stop, nothing is decided
    QString refusal;        ///< why the server can't work it out
    /// t8-484: the links after the removal (`SubAbility$`), planned with the removed count remembered as a number
    /// and the replaced damage bound as `ReplaceCount$DamageAmount`. The caller runs them after the counters come off.
    QList<std::shared_ptr<PlannedEffect>> followUp;
};

/// True when @p card has the line and, with @p alreadyRemoved counters planned to come off, its condition holds.
bool lineActive(const rules::CardScriptLibrary &library, const Server_Card *card, int alreadyRemoved = 0);

/// What the line does to one damage event. When the creature's controller could either spend its prevention @p shield
/// or lose (more) counters, neither is better for sure, so @p ask puts the question to them (CR 616.1). With several
/// sources @p shields lists the shields one by one, in the order they are used, and @p shield is not read.
Outcome decide(Server_Game *game,
               const rules::CardScriptLibrary &library,
               const Server_Player *victim,
               const Server_Card *card,
               const QList<Hit> &hits,
               bool combat,
               int shield,
               int alreadyRemoved,
               const std::function<bool(const PromptSpec &, QStringList &)> &ask,
               const QList<Shield> &shields = {});

} // namespace damagecounters

#endif
