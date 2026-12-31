#include "server_draft.h"

#include "server_prerelease_pools.h"

#include <algorithm>

Server_Draft::Server_Draft(const QStringList &seats, int packCount)
    : names(seats), packsPerPlayer(qBound(1, packCount, kMaxPacks)), submitted(seats.size()),
      hasPack(seats.size(), false), current(seats.size()), drafted(seats.size()), pickedThisWave(seats.size(), false)
{
}

int Server_Draft::seatOf(const QString &player) const
{
    return names.indexOf(player);
}

bool Server_Draft::hasSubmitted(const QString &player) const
{
    const int seat = seatOf(player);
    return seat >= 0 && hasPack.at(seat);
}

QStringList Server_Draft::missingPacks() const
{
    QStringList out;
    for (int i = 0; i < names.size(); ++i) {
        if (!hasPack.at(i)) {
            out.append(names.at(i));
        }
    }
    return out;
}

Server_Draft::Status
Server_Draft::submitPacks(const QString &player, const QList<QList<PrereleasePoolCard>> &packs, QString *why)
{
    const auto refuse = [why](Status status, const char *text) {
        if (why) {
            *why = QString::fromLatin1(text);
        }
        return status;
    };
    const int seat = seatOf(player);
    if (seat < 0) {
        return refuse(Status::UnknownPlayer, "only a seated player can submit packs");
    }
    if (isStarted) {
        return refuse(Status::AlreadyStarted, "the draft has already started");
    }
    if (hasPack.at(seat)) {
        return refuse(Status::AlreadySubmitted, "you already submitted your packs");
    }
    if (packs.size() != packsPerPlayer) {
        return refuse(Status::BadPacks, "the number of packs is wrong");
    }
    // Validate against a local size: a refused submission must not pin the pod's pack size.
    int packSize = expectedPackSize;
    for (const QList<PrereleasePoolCard> &pack : packs) {
        if (pack.isEmpty()) {
            return refuse(Status::BadPacks, "a pack is empty");
        }
        if (pack.size() > kMaxPackCards) {
            return refuse(Status::BadPacks, "a pack has too many cards");
        }
        if (packSize != 0 && pack.size() != packSize) {
            return refuse(Status::BadPacks, "the packs of the pod are not the same size");
        }
        for (const PrereleasePoolCard &card : pack) {
            if (card.name().empty()) {
                return refuse(Status::BadPacks, "a card has no name");
            }
            if (Server_PrereleasePools::hasOversizedField(card)) {
                return refuse(Status::BadPacks, "a card's text is too long");
            }
            if (card.count() != 1) {
                return refuse(Status::BadPacks, "a pack card must be one copy");
            }
        }
        if (packSize == 0) {
            packSize = pack.size();
        }
    }
    expectedPackSize = packSize;
    submitted[seat] = packs;
    hasPack[seat] = true;
    if (!missingPacks().isEmpty()) {
        return Status::Ok;
    }
    isStarted = true;
    dealRound();
    return Status::Ok;
}

void Server_Draft::dealRound()
{
    ++round;
    pickInRound = 1;
    pickedInWave = 0;
    pickedThisWave.fill(false);
    for (int seat = 0; seat < names.size(); ++seat) {
        current[seat] = submitted.at(seat).at(round - 1);
    }
}

void Server_Draft::finishWave()
{
    if (current.isEmpty() || current.at(0).isEmpty()) {
        if (round >= packsPerPlayer) {
            isComplete = true;
            return;
        }
        dealRound();
        return;
    }
    // Pass on: left in an odd round, right in an even one.
    const int size = names.size();
    const int direction = round % 2 == 1 ? 1 : -1;
    QList<QList<PrereleasePoolCard>> passed(size);
    for (int seat = 0; seat < size; ++seat) {
        passed[(seat + direction + size) % size] = current.at(seat);
    }
    current = passed;
    ++pickInRound;
    pickedInWave = 0;
    pickedThisWave.fill(false);
}

QList<PrereleasePoolCard> Server_Draft::currentPack(const QString &player) const
{
    const int seat = seatOf(player);
    return seat < 0 || !isStarted ? QList<PrereleasePoolCard>() : current.at(seat);
}

bool Server_Draft::hasPickedThisWave(const QString &player) const
{
    const int seat = seatOf(player);
    // Before the first round is dealt, pickedThisWave is empty: no seat has picked yet.
    return isStarted && seat >= 0 && seat < pickedThisWave.size() && pickedThisWave.at(seat);
}

QList<PrereleasePoolCard> Server_Draft::pool(const QString &player) const
{
    const int seat = seatOf(player);
    return seat < 0 ? QList<PrereleasePoolCard>() : drafted.at(seat);
}

Server_Draft::Status Server_Draft::pick(const QString &player, int cardIndex)
{
    const int seat = seatOf(player);
    if (seat < 0) {
        return Status::UnknownPlayer;
    }
    if (!isStarted) {
        return Status::NotStarted;
    }
    if (isComplete) {
        return Status::WrongPhase;
    }
    if (pickedThisWave.at(seat)) {
        return Status::AlreadyPicked;
    }
    if (cardIndex < 0 || cardIndex >= current.at(seat).size()) {
        return Status::BadIndex;
    }
    drafted[seat].append(current[seat].takeAt(cardIndex));
    pickedThisWave[seat] = true;
    if (++pickedInWave == names.size()) {
        finishWave();
    }
    return Status::Ok;
}
