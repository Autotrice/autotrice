#ifndef SERVER_TEXT_BOX_SWAP_H
#define SERVER_TEXT_BOX_SWAP_H

#include <QtGlobal>

namespace rules
{
struct CardFace;
}

/**
 * One text-box exchange (CR 612, layer 3): two permanents, each reading the other's printed text box. Kept by
 * Server_Game as serials and zone-change counts, so a card that left and came back is a new object and holds nothing.
 * The faces each side received are kept as pointers into the script library, so a swap outlives its partner.
 * Read by serverrules::faceOf; undone by removing the record.
 */
struct TextBoxSwap
{
    int id = -1;
    /// #4643: the permanents are held by Server_Card::getSerial(), never by pointer: a token partner is deleted when it
    /// leaves the battlefield and the swap outlives it. A change of controller moves the permanent to another table
    /// slot with a new id, but it is the same object (CR 110.2) with the same serial.
    quintptr serialA = 0;
    int zoneChangesA = -1;
    quintptr serialB = 0;
    int zoneChangesB = -1;
    /// The enchantment (or other source) the swap lasts for, by serial; 0 when it is not tied to a source.
    quintptr sourceSerial = 0;
    int sourceZoneChanges = -1;
    /// True: the swap ends when either permanent leaves the battlefield (no `Duration$`). False: it holds while the
    /// source stays, whatever happens to the partner (`Duration$ AsLongAsInPlay`).
    bool endsWithEither = false;
    const rules::CardFace *facesForA = nullptr; ///< the text box A reads: B's printed face
    const rules::CardFace *facesForB = nullptr; ///< the text box B reads: A's printed face

    bool operator==(const TextBoxSwap &) const = default;
};

#endif
