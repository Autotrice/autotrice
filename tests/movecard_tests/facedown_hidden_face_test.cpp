/** @file facedown_hidden_face_test.cpp
 *  @brief CR 708.2a: no message names the hidden card of a face-down permanent, and its ward {2} follows from
 * how it was put face down (cast for its disguise cost, cloaked), never from the hidden card. Made-up cards.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_sba.h"
#include "game/server_stack_service.h"
#include "movecard_test_fixture.h"
#include "server_response_containers.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;
using movecard_test::ScriptedServer;
using movecard_test::SeenEventsUserInterface;

const char *kHidden = "Secret Illusion";

const char *kScripts[][2] = {
    {"secret", "Name:Secret Illusion\nManaCost:3 U\nTypes:Creature Illusion\nPT:3/3\nK:Disguise:3 U\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"foliage", "Name:Test Foliage\nManaCost:2 G\nTypes:Enchantment\n"
                "S:Mode$ CantTarget | ValidTarget$ Creature | ValidSA$ Spell | Description$ No spells.\n"},
    {"pacifism", "Name:Test Pacifism\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "A:SP$ Attach | ValidTgts$ Creature | AILogic$ Curse\n"},
    {"ward", "Name:Test White Ward\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
             "AddKeyword$ Protection:Card.White:white:Card.CardUID_HostCardUID\n"},
    {"bluebond", "Name:Test Blue Bond\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature.Blue\n"},
    {"graveaura", "Name:Test Grave Aura\nManaCost:1 B\nTypes:Enchantment Aura\n"
                  "K:Enchant:Creature.inZoneGraveyard:creature card in a graveyard\n"},
    {"manifest", "Name:Test Manifester\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Manifest | Amount$ 1\n"},
    {"cloak", "Name:Test Cloaker\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Cloak | Amount$ 1\n"},
    {"steal", "Name:Test Steal\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"faceup",
     "Name:Test Face Up\nManaCost:1 U\nTypes:Instant\nA:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceUp\n"},
    {"facedown",
     "Name:Test Face Down\nManaCost:1 U\nTypes:Instant\nA:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceDown\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString::fromLatin1(script[1]).section(QLatin1Char('\n'), 0, 0).mid(5);
        for (int i = 0; i < 2; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FaceDownHiddenFaceTest
    : public movecard_test::MoveCardTestBase<3, LowestRng, SeenEventsUserInterface, ScriptedServer>
{
protected:
    ResponseContainer rc{0};

    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck()}, rc);
        forgetSeen(); // each player was shown their own opening hand
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first @p name from the library or hand to @p to outside any command; no client is told.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                return cards[i];
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        asJudgeIfBuried(player, command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    void moveFaceDown(Server_Player *player, const Server_Card *card, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        auto *moved = cmd->mutable_cards_to_move()->add_card();
        moved->set_card_id(card->getId());
        moved->set_face_down(true);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        ASSERT_EQ(send(player, command), Response::RespOk);
        ASSERT_TRUE(card->getFaceDown());
    }

    void flip(Server_Player *player, const Server_Card *card, bool faceDown)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(faceDown);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    void attach(Server_Player *player, const Server_Card *aura, const Server_Card *host)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_card_id(aura->getId());
        cmd->set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(host->getId());
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    /// Puts @p name on @p caster's stack, pointed at @p target.
    Server_Card *aim(Server_Player *caster, const QString &name, const Server_Card *target)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(caster->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        EXPECT_EQ(send(caster, command), Response::RespOk);
        return spell;
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *spell)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// The hidden card on players[1]'s battlefield, face down as @p how puts it there.
    Server_Card *hiddenBy(FaceDownBy how)
    {
        if (how == FaceDownBy::Disguise) {
            Server_Card *card = put(players[1], kHidden, ZoneNames::HAND);
            moveFaceDown(players[1], card, ZoneNames::STACK);
            moveFaceDown(players[1], card, ZoneNames::TABLE);
            return card;
        }
        Server_Card *card = put(players[1], kHidden, ZoneNames::EXILE);
        CardToMove toTop;
        toTop.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[1]->moveCard(ges, card->getZone(), {&toTop}, zone(players[1], ZoneNames::DECK), 0, 0),
                  Response::RespOk);
        Server_Card *spell =
            put(players[1], how == FaceDownBy::Cloak ? "Test Cloaker" : "Test Manifester", ZoneNames::STACK);
        EXPECT_EQ(resolve(players[1], spell), Response::RespOk);
        EXPECT_EQ(card->getZone(), zone(players[1], ZoneNames::TABLE));
        EXPECT_TRUE(card->getFaceDown());
        return card;
    }

    bool hasWard(const Server_Card *card)
    {
        return combatKeywordsOf(server.library, card).contains(QStringLiteral("Ward:2"));
    }

    /// The card and reason of every notice any player was sent.
    QString notices() const
    {
        QString all;
        for (const SeenEventsUserInterface *ui : uis) {
            for (const GameEvent &event : ui->seen) {
                if (event.HasExtension(Event_GameLogNotice::ext)) {
                    const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                    all += QString::fromStdString(notice.card_name() + ": " + notice.reason() + "\n");
                }
            }
        }
        return all;
    }

    /// No notice names the hidden card to anyone, and no event at all names it to another player.
    void expectHidden() const
    {
        EXPECT_FALSE(notices().contains(QLatin1String(kHidden))) << notices().toStdString();
        for (int i : {0, 2}) {
            for (const GameEvent &event : uis[i]->seen) {
                EXPECT_EQ(event.DebugString().find(kHidden), std::string::npos) << event.DebugString();
            }
        }
    }

    void forgetSeen()
    {
        for (SeenEventsUserInterface *ui : uis) {
            ui->seen.clear();
        }
    }
};

TEST_F(FaceDownHiddenFaceTest, ASpellThatLosesItsFaceDownTargetDoesNotNameIt)
{
    Server_Card *hidden = hiddenBy(FaceDownBy::Other);
    Server_Card *zap = aim(players[0], "Test Zap", hidden);
    put(players[1], "Test Foliage");
    forgetSeen();
    resolve(players[0], zap);
    EXPECT_EQ(hidden->getZone(), zone(players[1], ZoneNames::TABLE));
    EXPECT_TRUE(notices().contains(QLatin1String("a face-down card can't be targeted: Test Foliage forbids it")))
        << notices().toStdString();
    expectHidden();
}

TEST_F(FaceDownHiddenFaceTest, AnAuraThatFallsOffDoesNotNameItsFaceDownHost)
{
    Server_Card *hidden = hiddenBy(FaceDownBy::Other);
    Server_Card *pacifism = put(players[0], "Test Pacifism");
    attach(players[0], pacifism, hidden);
    Server_Card *ward = put(players[1], "Test White Ward");
    forgetSeen();
    attach(players[1], ward, hidden); // the creature has protection from white now
    EXPECT_EQ(pacifism->getZone(), zone(players[0], ZoneNames::GRAVE));
    EXPECT_TRUE(notices().contains(QLatin1String("is attached to a face-down card, which has protection from it")))
        << notices().toStdString();
    expectHidden();
}

TEST_F(FaceDownHiddenFaceTest, AnAuraThatCannotEnchantItsHostTurnedFaceDownDoesNotNameIt)
{
    Server_Card *hidden = put(players[1], kHidden);
    Server_Card *bond = put(players[0], "Test Blue Bond");
    attach(players[0], bond, hidden);
    EXPECT_TRUE(computeAdvisorySbas(game, server.library).isEmpty()) << "a blue creature is a legal host";
    forgetSeen();
    flip(players[1], hidden, true); // colourless now
    EXPECT_TRUE(notices().contains(QLatin1String("is attached to a face-down card, which it can't enchant")))
        << notices().toStdString();
    expectHidden();
}

TEST_F(FaceDownHiddenFaceTest, AFaceUpGraveyardHostKeepsItsName)
{
    Server_Card *land = put(players[0], "Forest", ZoneNames::GRAVE);
    Server_Card *aura = put(players[0], "Test Grave Aura");
    aura->setEnchantedGraveHost(land->getId(), players[0]->getPlayerId());
    const QList<SbaFinding> findings = computeAdvisorySbas(game, server.library);
    ASSERT_EQ(findings.size(), 1);
    EXPECT_EQ(findings[0].reason.toStdString(), "Test Grave Aura is attached to Forest, which it can't enchant");
}

TEST_F(FaceDownHiddenFaceTest, WardFollowsFromHowItWasPutFaceDown)
{
    EXPECT_TRUE(hasWard(hiddenBy(FaceDownBy::Disguise)));
    EXPECT_FALSE(hasWard(hiddenBy(FaceDownBy::Other))) << "a manifested Disguise card";
    expectHidden();
}

TEST_F(FaceDownHiddenFaceTest, ACloakedCardHasWard)
{
    EXPECT_TRUE(hasWard(hiddenBy(FaceDownBy::Cloak)));
}

TEST_F(FaceDownHiddenFaceTest, ACardPutFaceDownByHandHasNoWard)
{
    Server_Card *dropped = put(players[1], kHidden, ZoneNames::HAND);
    moveFaceDown(players[1], dropped, ZoneNames::TABLE);
    EXPECT_FALSE(hasWard(dropped));
    Server_Card *turned = put(players[1], kHidden);
    flip(players[1], turned, true);
    EXPECT_FALSE(hasWard(turned));
    Server_Card *cast = put(players[2], kHidden, ZoneNames::HAND);
    moveFaceDown(players[2], cast, ZoneNames::STACK);
    moveFaceDown(players[2], cast, ZoneNames::TABLE);
    EXPECT_TRUE(hasWard(cast));
    flip(players[2], cast, false);
    EXPECT_FALSE(hasWard(cast));
    flip(players[2], cast, true);
    EXPECT_FALSE(hasWard(cast)) << "turned face down again, not cast";
}

TEST_F(FaceDownHiddenFaceTest, WardStaysRightThroughAControlChangeAndItsUndo)
{
    for (const FaceDownBy how : {FaceDownBy::Disguise, FaceDownBy::Other}) {
        const bool ward = how == FaceDownBy::Disguise;
        Server_Card *hidden = hiddenBy(how);
        Server_Card *steal = aim(players[0], "Test Steal", hidden);
        ASSERT_EQ(resolve(players[0], steal), Response::RespOk);
        ASSERT_EQ(hidden->getZone(), zone(players[0], ZoneNames::TABLE));
        EXPECT_EQ(hasWard(hidden), ward);
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        ASSERT_EQ(hidden->getZone(), zone(players[1], ZoneNames::TABLE));
        EXPECT_EQ(hasWard(hidden), ward);
    }
}

TEST_F(FaceDownHiddenFaceTest, ACloakedCardKeepsWardThroughAControlChangeAndItsUndo)
{
    Server_Card *hidden = hiddenBy(FaceDownBy::Cloak);
    ASSERT_EQ(resolve(players[0], aim(players[0], "Test Steal", hidden)), Response::RespOk);
    ASSERT_EQ(hidden->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_TRUE(hasWard(hidden));
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_TRUE(hasWard(hidden));
}

TEST_F(FaceDownHiddenFaceTest, UndoingItsDestructionPutsTheWardBack)
{
    for (const FaceDownBy how : {FaceDownBy::Disguise, FaceDownBy::Other}) {
        Server_Card *hidden = hiddenBy(how);
        ASSERT_EQ(resolve(players[0], aim(players[0], "Test Zap", hidden)), Response::RespOk);
        ASSERT_EQ(hidden->getZone(), zone(players[1], ZoneNames::GRAVE));
        EXPECT_EQ(hidden->getFaceDownBy(), FaceDownBy::Other) << "a new object (CR 400.7)";
        ASSERT_EQ(undo(players[0]), Response::RespOk);
        ASSERT_TRUE(hidden->getFaceDown());
        EXPECT_EQ(hasWard(hidden), how == FaceDownBy::Disguise);
    }
}

TEST_F(FaceDownHiddenFaceTest, TurnedUpAndDownByEffectsAndUndone)
{
    Server_Card *hidden = hiddenBy(FaceDownBy::Disguise);
    ASSERT_EQ(resolve(players[1], aim(players[1], "Test Face Up", hidden)), Response::RespOk);
    ASSERT_FALSE(hidden->getFaceDown());
    EXPECT_FALSE(hasWard(hidden));
    ASSERT_EQ(resolve(players[1], aim(players[1], "Test Face Down", hidden)), Response::RespOk);
    ASSERT_TRUE(hidden->getFaceDown());
    EXPECT_FALSE(hasWard(hidden)) << "an effect turned it face down; it was not cast that way";
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    ASSERT_FALSE(hidden->getFaceDown());
    ASSERT_EQ(undo(players[1]), Response::RespOk); // the second spell's arrow is an entry of its own
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    ASSERT_TRUE(hidden->getFaceDown());
    EXPECT_TRUE(hasWard(hidden)) << "face down as it was cast";
}

} // namespace
