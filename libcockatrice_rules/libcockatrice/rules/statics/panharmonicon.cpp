#include "static_checks.h"

#include "../panharmonicon_static.h"

namespace rules
{
namespace statics
{

/// Panharmonicon-style extra ETB triggers, and their inverse (Mode$ DisableTriggers: Torpor Orb, Hushbringer).
bool checkPanharmonicon(const CardFace &, const ScriptAbility &ability, QStringList &)
{
    // Panharmonicon: the server offers a matching "enters" trigger one more time (offerTriggers); DisableTriggers: it
    // does not offer it at all.
    if (PanharmoniconStatic::parse(ability).isSupported()) {
        return true;
    }
    return false;
}

} // namespace statics
} // namespace rules
