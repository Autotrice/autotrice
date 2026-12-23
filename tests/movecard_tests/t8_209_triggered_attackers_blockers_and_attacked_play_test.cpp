/** @file t8_209_triggered_attackers_blockers_and_attacked_play_test.cpp
 *  @brief T8-209: SacrificeAll reads the event's attackers and blockers (Defined$ TriggeredAttackers /
 *         TriggeredBlockers) from an attack or block trigger's record. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    // The Tide of War shapes: a BlockersDeclared trigger sacrificing the blockers (or the attackers).
    {"tide_block", "Name:Test Tide Block\nManaCost:2 R\nTypes:Enchantment\n"
                   "T:Mode$ BlockersDeclared | Execute$ TrigSac | TriggerZones$ Battlefield\n"
                   "SVar:TrigSac:DB$ SacrificeAll | Defined$ TriggeredBlockers\n"},
    {"tide_attack", "Name:Test Tide Attack\nManaCost:2 R\nTypes:Enchantment\n"
                    "T:Mode$ AttackersDeclared | Execute$ TrigSac | TriggerZones$ Battlefield\n"
                    "SVar:TrigSac:DB$ SacrificeAll | Defined$ TriggeredAttackers\n"},
    {"attacker", "Name:Test Attacker\nManaCost:1 R\nTypes:Creature Goblin\nPT:3/3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    // The Zurzoth, Chaos Rider shape: an attack trigger drawing for the attacked players and you, then each of you
    // discarding at random.
    {"zurzoth", "Name:Test Zurzoth\nManaCost:2 R\nTypes:Legendary Creature Devil\nPT:2/3\n"
                "T:Mode$ AttackersDeclared | ValidAttackers$ Devil.YouCtrl | AttackedTarget$ Player | Execute$ TrigDraw "
                "| TriggerZones$ Battlefield\n"
                "SVar:TrigDraw:DB$ Draw | Defined$ TriggeredAttackedTarget & You | NumCards$ 1 | SubAbility$ DBDiscard\n"
                "SVar:DBDiscard:DB$ Discard | Defined$ TriggeredAttackedTarget & You | NumCards$ 1 | Mode$ Random\n"},
    {"devil", "Name:Test Devil\nManaCost:1 R\nTypes:Creature Devil\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tide Block", "Test Tide Attack", "Test Attacker", "Test Bear", "Test Ogre",
                             "Test Zurzoth", "Test Devil"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_209TriggeredAttackersBlockersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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
        ResponseContainer rc{0};
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
        for (int i = 0; i < 3; ++i) {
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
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
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {
                            {"Test Attacker", "3/3"}, {"Test Bear", "2/2"}, {"Test Ogre", "4/4"}};
                        if (pts.contains(name)) {
                            card->setPT(pts.value(name));
                        }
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

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_unconfirm(false);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    ResponseContainer rc{0};
};

/// The support check of one trigger and its Execute$ chain, as the coverage dump runs it.
bool triggerSupported(const char *triggerAndChain)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + QString::fromLatin1(triggerAndChain);
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (ability.source.startsWith(QLatin1String("T:"))) {
            return ability.supported;
        }
    }
    return false;
}

// The event's own list is what may be sacrificed: a block trigger supplies the blocked attackers and their blockers,
// an attack trigger the attackers only (nothing blocks yet). The other list stays manual.
TEST_F(T8_209TriggeredAttackersBlockersTest, SacrificeAllReadsTheEventsOwnList)
{
    EXPECT_TRUE(triggerSupported("T:Mode$ BlockersDeclared | Execute$ X | TriggerZones$ Battlefield\n"
                                 "SVar:X:DB$ SacrificeAll | Defined$ TriggeredBlockers\n"));
    EXPECT_TRUE(triggerSupported("T:Mode$ BlockersDeclared | Execute$ X | TriggerZones$ Battlefield\n"
                                 "SVar:X:DB$ SacrificeAll | Defined$ TriggeredAttackers\n"));
    EXPECT_TRUE(triggerSupported("T:Mode$ AttackersDeclared | Execute$ X | TriggerZones$ Battlefield\n"
                                 "SVar:X:DB$ SacrificeAll | Defined$ TriggeredAttackers\n"));
    EXPECT_FALSE(triggerSupported("T:Mode$ AttackersDeclared | Execute$ X | TriggerZones$ Battlefield\n"
                                  "SVar:X:DB$ SacrificeAll | Defined$ TriggeredBlockers\n"));
    // Outside any trigger the record is empty, so the link stays manual.
    EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ SacrificeAll | Defined$ TriggeredBlockers"))
                     .isEmpty());
}

// Tide of War's winning flip: every creature blocking the attacker is sacrificed, and undo brings them back.
TEST_F(T8_209TriggeredAttackersBlockersTest, BlockersDeclaredSacrificesEveryBlockerAndUndoes)
{
    startGame();
    place(players[0], "Test Tide Block", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[1], "Test Ogre", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], bear, goblin), Response::RespOk);
    ASSERT_EQ(block(players[1], ogre, goblin), Response::RespOk);
    ASSERT_EQ(confirm(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "one BlockersDeclared offer names both blockers";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Ogre"), 1);
    EXPECT_EQ(goblin->getZone()->getName(), QLatin1String(ZoneNames::TABLE)) << "the attacker is not sacrificed";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Ogre"), 0);
}

// Tide of War's losing flip: every blocked attacker is sacrificed, and undo brings them back.
TEST_F(T8_209TriggeredAttackersBlockersTest, AttackersDeclaredSacrificesEveryAttackerAndUndoes)
{
    startGame();
    place(players[0], "Test Tide Attack", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "one AttackersDeclared offer names both attackers";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Attacker"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Attacker"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

// Zurzoth, Chaos Rider: "you and those players each draw a card, then discard a card at random". The attacked
// player and the trigger's controller are both named, from the declaration's attacked players.
TEST_F(T8_209TriggeredAttackersBlockersTest, AttackedTargetAndYouSupported)
{
    EXPECT_TRUE(triggerSupported("T:Mode$ AttackersDeclared | ValidAttackers$ Devil.YouCtrl | AttackedTarget$ Player "
                                 "| Execute$ X | TriggerZones$ Battlefield\n"
                                 "SVar:X:DB$ Draw | Defined$ TriggeredAttackedTarget & You | NumCards$ 1\n"));
    EXPECT_TRUE(triggerSupported("T:Mode$ AttackersDeclared | ValidAttackers$ Devil.YouCtrl | AttackedTarget$ Player "
                                 "| Execute$ X | TriggerZones$ Battlefield\n"
                                 "SVar:X:DB$ Discard | Defined$ TriggeredAttackedTarget & You | NumCards$ 1 | Mode$ Random\n"));
}

TEST_F(T8_209TriggeredAttackersBlockersTest, AttackedPlayersAndYouDrawThenDiscardAndUndoes)
{
    startGame();
    place(players[0], "Test Zurzoth", ZoneNames::TABLE);
    Server_Card *devil = place(players[0], "Test Devil", ZoneNames::TABLE);
    const int hand0 = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int hand1 = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int hand2 = zone(players[2], ZoneNames::HAND)->getCards().size();
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], devil, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    // Draw one, then discard one at random: the hand size is unchanged, one card is in each graveyard.
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), hand2) << "the unattacked player is not named";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[2], ZoneNames::GRAVE)->getCards().size(), 0);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1);
}

} // namespace
