/** @file gained_abilities_test.cpp
 *  @brief GRANTED-ABILITIES-REST: `GainsAbilitiesOf$` statics (Necrotic Ooze, Experiment Kraj, Mirran Safehouse),
 * granted lines marked `Secondary$` and granted lines with an activation gate, on real Forge cards (FORGE_CARDSFOLDER).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Necrotic Ooze", "Experiment Kraj", "Mirran Safehouse", "Guul Draz Assassin", "Bottle Gnomes",
          "Llanowar Elves", "Reassembling Skeleton", "Gated Gnomes", "Gate Giver"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GainedAbilitiesBase : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        if (folder.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        for (const char *file :
             {"n/necrotic_ooze.txt", "e/experiment_kraj.txt", "m/mirran_safehouse.txt", "g/guul_draz_assassin.txt",
              "b/bottle_gnomes.txt", "l/llanowar_elves.txt", "r/reassembling_skeleton.txt", "p/possessed_aven.txt",
              "t/trazyn_the_infinite.txt", "r/robaran_mercenaries.txt", "d/dark_impostor.txt"}) {
            QFile f(folder + "/" + file);
            ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << "FORGE_CARDSFOLDER missing " << file;
            server.library.addScript(file, QString::fromUtf8(f.readAll()));
        }
        // A gate that names the controller's board, printed and granted.
        server.library.addScript("gated", "Name:Gated Gnomes\nManaCost:1\nTypes:Artifact Creature Gnome\nPT:1/1\n"
                                          "A:AB$ GainLife | Cost$ Sac<1/CARDNAME> | LifeAmount$ 2 | "
                                          "IsPresent$ Elf.YouCtrl\n");
        server.library.addScript("giver", "Name:Gate Giver\nManaCost:1\nTypes:Enchantment\n"
                                          "S:Mode$ Continuous | Affected$ Creature | AddAbility$ Gain\n"
                                          "SVar:Gain:AB$ GainLife | Cost$ Sac<1/CARDNAME> | LifeAmount$ 1 | "
                                          "IsPresent$ Elf.YouCtrl\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    void startGame(bool automate = true)
    {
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
                          .automateCardEffects = automate};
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
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p player's battlefield, outside any command.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> deck = zone(player, from)->getCards();
            for (int i = 0; i < deck.size(); ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(QLatin1String(from) == QLatin1String(ZoneNames::DECK) ? i : deck[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                        if (!before.contains(card)) {
                            return card;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

static int counterOf(Server_Player *player, const QString &name)
{
    for (const Server_Counter *c : player->getCounters()) {
        if (c->getName() == name) {
            return c->getCount();
        }
    }
    return -1;
}

static int lifeOf(Server_Player *player)
{
    return counterOf(player, QStringLiteral("life"));
}

/// The key Command_ActivateAbility.ability_key names for @p svar granted by @p grantor.
static std::string keyOf(const Server_Card *grantor, const char *svar)
{
    return QStringLiteral("G:%1:%2:%3")
        .arg(grantor->getZone()->getPlayer()->getPlayerId())
        .arg(grantor->getId())
        .arg(QLatin1String(svar))
        .toStdString();
}

class GainedAbilitiesTest : public GainedAbilitiesBase
{
protected:
    Response::ResponseCode activate(Server_Player *player,
                                    Server_Card *card,
                                    const std::string &key,
                                    bool payCost,
                                    Server_Card **token = nullptr)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_key(key);
        cmd.set_pay_cost(payCost);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (token) {
            *token = nullptr;
            for (Server_Card *c : zone(player, ZoneNames::STACK)->getCards()) {
                if (c->isOfferedAbility()) {
                    *token = c;
                }
            }
        }
        return code;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *token)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        GameEventStorage ges;
        ResponseContainer undoRc(0);
        return player->cmdUndoMana(cmd, undoRc, ges);
    }

    void toGrave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    Response::ResponseCode tap(Server_Player *player, Server_Card *card, const std::string &key)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        cmd.set_ability_key(key);
        ResponseContainer tapRc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, tapRc, ges);
    }

    static void addCounters(Server_Card *card, const char *type, int count)
    {
        EXPECT_TRUE(card->setCounterByType(QLatin1String(type), count));
    }

    QStringList vetoOf(const char *name)
    {
        const auto lookup = server.library.find(name);
        if (!lookup) {
            return {QStringLiteral("no script")};
        }
        const rules::FaceSupport check = rules::checkSupport(lookup.script->faces[lookup.face]);
        return check.vetoed ? check.vetoReasons : QStringList();
    }
};

TEST_F(GainedAbilitiesTest, GainedSecondaryAndColourLinesNoLongerVeto)
{
    for (const char *name : {"Necrotic Ooze", "Experiment Kraj", "Mirran Safehouse", "Trazyn the Infinite",
                             "Robaran Mercenaries", "Guul Draz Assassin", "Possessed Aven"}) {
        EXPECT_TRUE(vetoOf(name).isEmpty()) << name << ": " << vetoOf(name).join(",").toStdString();
    }
    EXPECT_TRUE(vetoOf("Dark Impostor").isEmpty())
        << "the exile record answers the cards exiled with it: " << vetoOf("Dark Impostor").join(",").toStdString();
}

TEST_F(GainedAbilitiesTest, OozeUsesAnOpponentsGraveyardCreatureAsItsOwnAndUndoes)
{
    startGame();
    Server_Card *ooze = put(players[0], "Necrotic Ooze");
    Server_Card *gnomes = put(players[1], "Bottle Gnomes");
    ASSERT_NE(ooze, nullptr);
    ASSERT_NE(gnomes, nullptr);
    const int oozeId = ooze->getId();
    const std::string key = keyOf(ooze, "Bottle Gnomes#0");
    EXPECT_NE(activate(players[0], ooze, key, true), Response::RespOk) << "the Gnomes are not in a graveyard yet";
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(oozeId), nullptr) << "a refusal sacrifices nothing";
    toGrave(players[1], gnomes);

    const int life = lifeOf(players[0]);
    const int otherLife = lifeOf(players[1]);
    Server_Card *token = nullptr;
    ASSERT_EQ(activate(players[0], ooze, key, true, &token), Response::RespOk);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(oozeId), nullptr) << "CARDNAME is the Ooze";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1) << "the Gnomes card stays where it is";
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 3) << "You is the Ooze's controller";
    EXPECT_EQ(lifeOf(players[1]), otherLife);

    Command_UndoResolve undo;
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty()) << "the Ooze is back";
}

TEST_F(GainedAbilitiesTest, OnlyAbilitiesThatWorkOnTheBattlefieldAreGained)
{
    startGame();
    Server_Card *ooze = put(players[0], "Necrotic Ooze");
    toGrave(players[0], put(players[0], "Reassembling Skeleton"));
    EXPECT_NE(activate(players[0], ooze, keyOf(ooze, "Reassembling Skeleton#0"), false), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(GainedAbilitiesTest, OozeTapsForAGraveyardElfsManaAndUndoes)
{
    startGame();
    Server_Card *ooze = put(players[0], "Necrotic Ooze");
    toGrave(players[0], put(players[0], "Llanowar Elves"));
    ooze->setTapped(false);
    ooze->setSummoningSick(false);
    const std::string key = keyOf(ooze, "Llanowar Elves#0");
    const int before = counterOf(players[0], QStringLiteral("g"));
    ASSERT_EQ(tap(players[0], ooze, key), Response::RespOk);
    EXPECT_TRUE(ooze->getTapped());
    EXPECT_EQ(counterOf(players[0], QStringLiteral("g")), before + 1);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_FALSE(ooze->getTapped());
    EXPECT_EQ(counterOf(players[0], QStringLiteral("g")), before);
}

TEST_F(GainedAbilitiesTest, SafehouseHasABasicLandsIntrinsicMana)
{
    startGame();
    Server_Card *safehouse = put(players[0], "Mirran Safehouse");
    const std::string key = keyOf(safehouse, "Forest#G");
    const int before = counterOf(players[0], QStringLiteral("g"));
    EXPECT_NE(tap(players[0], safehouse, key), Response::RespOk);
    EXPECT_FALSE(safehouse->getTapped());
    toGrave(players[1], put(players[1], "Forest"));
    ASSERT_EQ(tap(players[0], safehouse, key), Response::RespOk);
    EXPECT_EQ(counterOf(players[0], QStringLiteral("g")), before + 1);
}

TEST_F(GainedAbilitiesTest, KrajFollowsTheCounterAndTheOtherCreature)
{
    startGame();
    Server_Card *kraj = put(players[0], "Experiment Kraj");
    Server_Card *gnomes = put(players[1], "Bottle Gnomes");
    const std::string key = keyOf(kraj, "Bottle Gnomes#0");
    EXPECT_NE(activate(players[0], kraj, key, false), Response::RespOk) << "no +1/+1 counter";
    addCounters(gnomes, "P1P1", 1);
    EXPECT_EQ(gainedAbilitiesOf(game, server.library, kraj).size(), 1);
    EXPECT_TRUE(gainedAbilitiesOf(game, server.library, gnomes).isEmpty()) << "only Kraj gains";
    toGrave(players[1], gnomes);
    EXPECT_NE(activate(players[0], kraj, key, false), Response::RespOk) << "the creature left";
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(GainedAbilitiesTest, AnActivationGateReadsTheReceiversController)
{
    startGame();
    Server_Card *ooze = put(players[0], "Necrotic Ooze");
    Server_Card *giver = put(players[1], "Gate Giver");
    toGrave(players[0], put(players[0], "Gated Gnomes"));
    put(players[1], "Llanowar Elves");
    const std::string gained = keyOf(ooze, "Gated Gnomes#0");
    const std::string granted = keyOf(giver, "Gain");
    EXPECT_NE(activate(players[0], ooze, gained, false), Response::RespOk) << "only an opponent has an Elf";
    EXPECT_NE(activate(players[0], ooze, granted, false), Response::RespOk) << "the same for an AddAbility$ line";
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    put(players[0], "Llanowar Elves");
    EXPECT_EQ(activate(players[0], ooze, granted, false), Response::RespOk);
    EXPECT_EQ(activate(players[0], ooze, gained, false), Response::RespOk);
}

TEST_F(GainedAbilitiesTest, LevelUpCreatureActivatesItsSecondaryLine)
{
    startGame();
    Server_Card *assassin = put(players[0], "Guul Draz Assassin");
    EXPECT_NE(activate(players[0], assassin, keyOf(assassin, "LowLvl"), false), Response::RespOk);
    addCounters(assassin, "LEVEL", 2);
    Server_Card *token = nullptr;
    ASSERT_EQ(activate(players[0], assassin, keyOf(assassin, "LowLvl"), false, &token), Response::RespOk);
    ASSERT_NE(token, nullptr);
    const GrantedAbilityLine line = grantedAbilityLineOf(server.library, token);
    ASSERT_NE(line.face, nullptr);
    EXPECT_EQ(line.line.param("NumAtt"), "-2");
    EXPECT_NE(activate(players[0], assassin, keyOf(assassin, "HighLvl"), false), Response::RespOk);
}

TEST_F(GainedAbilitiesTest, AutomationOffChangesNothing)
{
    startGame(false);
    Server_Card *ooze = put(players[0], "Necrotic Ooze");
    toGrave(players[0], put(players[0], "Bottle Gnomes"));
    EXPECT_EQ(activate(players[0], ooze, keyOf(ooze, "Bottle Gnomes#0"), true), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

} // namespace
