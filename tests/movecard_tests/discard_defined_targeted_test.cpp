/** @file discard_defined_targeted_test.cpp
 *  @brief DB$ Discard / Sacrifice subabilities naming `Defined$ Targeted` / `TargetedPlayer` / `TargetedOrController`
 *         (the parent link's own target, e.g. Archon of Cruelty, Cephalid Broker). Has its own scripts and deck;
 *         scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    // Archon of Cruelty's shape: a targeted Sacrifice whose Discard subability names the same target by Defined$.
    {"gloom", "Name:Test Gloom Archon\nManaCost:4 B\nTypes:Sorcery\n"
              "A:SP$ Sacrifice | ValidTgts$ Player | SacValid$ Creature | SubAbility$ DBDiscard\n"
              "SVar:DBDiscard:DB$ Discard | Defined$ Targeted | NumCards$ 1 | Mode$ TgtChoose\n"},
    // Cephalid Broker's shape: Defined$ TargetedPlayer spelled out, no Sacrifice ahead of it.
    {"wring",
     "Name:Test Wring\nManaCost:3 U\nTypes:Sorcery\nA:SP$ Draw | ValidTgts$ Player | NumCards$ 2 | "
     "SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ TargetedPlayer | NumCards$ 2 | Mode$ TgtChoose\n"},
    // A creature-targeted link: Defined$ TargetedOrController falls back to the targeted card's controller.
    {"blight", "Name:Test Blight Pump\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Pump | ValidTgts$ Creature | "
               "SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ TargetedOrController | NumCards$ 1 | "
               "Mode$ TgtChoose\n"},
    // DISCARD-DEFINED: a delayed trigger carries the cards an earlier link remembered and the discard takes exactly
    // them.
    {"omen", "Name:Test Omen\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ RevealHand | Defined$ Player.Opponent | RememberRevealed$ True | SubAbility$ Delay\n"
             "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | RememberObjects$ "
             "Remembered | Execute$ DiscardIt\n"
             "SVar:DiscardIt:DB$ Discard | Mode$ Defined | DefinedCards$ DelayTriggerRemembered\n"},
    // DISCARD-DEFINED: `DefinedCards$ ValidHand <filter>` filters the hand of the player Defined$ names.
    {"purge",
     "Name:Test Purge\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ GainLife | ValidTgts$ Opponent | LifeAmount$ 1 | SubAbility$ DBDiscard\n"
     "SVar:DBDiscard:DB$ Discard | Defined$ Targeted | Mode$ Defined | DefinedCards$ ValidHand Card.nonLand\n"},
    // DISCARD-DEFINED: a set the resolver can't read where it resolves (no trigger set this off).
    {"junk", "Name:Test Junk\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ GainLife | ValidTgts$ Opponent | LifeAmount$ 1 | SubAbility$ DBDiscard\n"
             "SVar:DBDiscard:DB$ Discard | Defined$ Targeted | Mode$ Defined | DefinedCards$ TriggeredCard\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Gloom Archon", "Test Wring", "Test Blight Pump", "Test Omen", "Test Purge", "Test Junk"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiscardDefinedTargetedTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Moves every card of @p player's hand back into their library.
    void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, deck, 0, 0), Response::RespOk);
        }
    }

    /// Points @p source's arrow at @p to's player (no card target).
    Response::ResponseCode arrowAtPlayer(Server_Player *from, Server_Card *source, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        return send(from, command);
    }

    /// Points @p source's arrow at @p target, a card of @p to.
    Response::ResponseCode arrowAtCard(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }
};

TEST_F(DiscardDefinedTargetedTest, SacrificeThenDiscardDefinedTargetedHitsTheSameTargetedPlayer)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Forest", ZoneNames::HAND);
    const int handBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    Server_Card *spell = place(players[0], "Test Gloom Archon", ZoneNames::STACK);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().contains(bear), false) << "sacrificed the creature";
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore - 1) << "discarded from the same target";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 2) << "the creature and the discarded card";
}

TEST_F(DiscardDefinedTargetedTest, DefinedTargetedPlayerSpelledOutReadsTheSameTarget)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Wring", ZoneNames::STACK);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);

    const int handBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore + 2 - 2) << "drew two, discarded two";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 2);
}

TEST_F(DiscardDefinedTargetedTest, DefinedTargetedOrControllerFallsBackToTheTargetedCardsController)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[1], "Forest", ZoneNames::HAND);
    place(players[0], "Forest", ZoneNames::HAND);
    const int targetHandBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int casterHandBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *spell = place(players[0], "Test Blight Pump", ZoneNames::STACK);
    ASSERT_EQ(arrowAtCard(players[0], spell, players[1], bear), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), targetHandBefore - 1)
        << "the targeted creature's controller discarded, not the caster";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), casterHandBefore) << "the caster kept their hand";
}

// DISCARD-DEFINED: Mode$ Defined discards exactly the cards a Defined / DefinedCards set names, with no pick.

namespace
{
int countIn(Server_Player *player, const char *zoneName)
{
    return int(player->getZones().value(zoneName)->getCards().size());
}

int offersOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

Server_Card *firstOffer(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}
} // namespace

TEST_F(DiscardDefinedTargetedTest, DelayTriggerRememberedDiscardsTheCarriedCardsAndUndoReturnsThem)
{
    startGame();
    place(players[1], "Test Bear", ZoneNames::HAND);
    place(players[1], "Forest", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Omen", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "the delayed trigger is registered";
    game->setActivePhase(1); // upkeep
    ASSERT_EQ(offersOn(players[0]), 1);
    Server_Card *offer = firstOffer(players[0]);
    ASSERT_NE(offer, nullptr);

    const int handBefore = countIn(players[1], ZoneNames::HAND);
    const int graveBefore = countIn(players[1], ZoneNames::GRAVE);
    ASSERT_GT(handBefore, 0);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    EXPECT_EQ(countIn(players[1], ZoneNames::HAND), 0) << "every carried card was discarded";
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE), graveBefore + handBefore);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countIn(players[1], ZoneNames::HAND), handBefore) << "undo puts the cards back in the hand";
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE), graveBefore);
}

TEST_F(DiscardDefinedTargetedTest, DelayTriggerRememberedSkipsACardNoLongerInTheHand)
{
    startGame();
    place(players[1], "Test Bear", ZoneNames::HAND);
    place(players[1], "Forest", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Omen", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    emptyHand(players[1]); // the carried cards are no longer in the hand
    game->setActivePhase(1);
    ASSERT_EQ(offersOn(players[0]), 1);
    const int graveBefore = countIn(players[1], ZoneNames::GRAVE);
    ASSERT_EQ(resolveCmd(players[0], firstOffer(players[0])), Response::RespOk)
        << "nothing to discard is not a refusal";
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE), graveBefore);
}

TEST_F(DiscardDefinedTargetedTest, ValidHandFilterWithDefinedTargetedDiscardsOnlyMatchingCards)
{
    startGame();
    emptyHand(players[1]);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *forest = place(players[1], "Forest", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Purge", ZoneNames::STACK);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_FALSE(zone(players[1], ZoneNames::HAND)->getCards().contains(bear)) << "the nonland card was discarded";
    EXPECT_TRUE(zone(players[1], ZoneNames::HAND)->getCards().contains(forest)) << "the land was kept";
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().contains(bear));
}

TEST_F(DiscardDefinedTargetedTest, AnUnreadableDefinedSetIsRefused)
{
    startGame();
    emptyHand(players[1]);
    place(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Junk", ZoneNames::STACK);
    ASSERT_EQ(arrowAtPlayer(players[0], spell, players[1]), Response::RespOk);

    EXPECT_EQ(resolveCmd(players[0], spell), Response::RespContextError) << "the set is refused, left to hand play";
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1) << "nothing was discarded";
}

TEST_F(DiscardDefinedTargetedTest, ModeDefinedNeedsACardSetTheServerCanRead)
{
    const auto lookup = server.library.find(QStringLiteral("Test Purge"));
    ASSERT_TRUE(lookup.script != nullptr);
    const rules::CardFace &face = lookup.script->faces[lookup.face < 0 ? 0 : lookup.face];
    auto reasons = [&](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)), false, &face.svars, {},
                                       true);
    };
    EXPECT_TRUE(
        reasons("DB$ Discard | Defined$ Targeted | Mode$ Defined | DefinedCards$ ValidHand Card.nonLand").isEmpty());
    EXPECT_TRUE(reasons("DB$ Discard | Mode$ Defined | DefinedCards$ Remembered").isEmpty());
    EXPECT_FALSE(reasons("DB$ Discard | Mode$ Defined").isEmpty()) << "neither DefinedCards nor Defined";
    EXPECT_FALSE(reasons("DB$ Discard | Mode$ Defined | DefinedCards$ ValidHand Card.nonLand").isEmpty())
        << "ValidHand needs the player Defined$ names";
    EXPECT_FALSE(reasons("DB$ Discard | Mode$ Defined | DefinedCards$ Self").isEmpty())
        << "the ability token on the stack is not the card in hand";
    EXPECT_FALSE(reasons("DB$ Discard | Mode$ TgtChoose | DefinedCards$ Remembered").isEmpty())
        << "only Mode$ Defined reads a card set";
}

} // namespace
