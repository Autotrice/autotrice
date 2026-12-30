/** @file mana_eachcolor_test.cpp
 *  @brief Tests for `Produced$ Special EachColorAmong_Valid <selector>` (MANA-EACHCOLOR): one mana of each colour among
 *         the matching permanents, worked out when the ability is tapped; colourless does not count; undo restores.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"bloom", "Name:Test Bloom\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
              "A:AB$ Mana | Cost$ T | Produced$ Special EachColorAmong_Valid Permanent.YouCtrl\n"},
    {"elder", "Name:Test Elder\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
              "A:AB$ Mana | Cost$ T | Produced$ Special EachColorAmong_Valid Creature.YouCtrl\n"},
    {"red", "Name:Test Red\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    {"blue", "Name:Test Blue\nManaCost:1 U\nTypes:Creature Merfolk\nPT:1/1\n"},
    {"rock", "Name:Test Rock\nManaCost:3\nTypes:Artifact\n"},
    // The shape of Faeburrow Elder (see ColorsAmongRealCardTest for the real script).
    {"faeburrow", "Name:Test Faeburrow\nManaCost:1 G W\nTypes:Creature Treefolk Druid\nPT:0/0\n"
                  "S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ X | AddToughness$ X\n"
                  "SVar:X:Count$Valid Permanent.YouCtrl$Colors\n"
                  "A:AB$ Mana | Cost$ T | Produced$ Special EachColorAmong_Valid Permanent.YouCtrl\n"},
    {"exiled", "Name:Test Exiled\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ Special EachColorAmong_ExiledWith\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bloom", "Test Elder", "Test Red", "Test Blue", "Test Rock", "Test Exiled", "Test Faeburrow"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class ManaTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
    }

    /// The card's P/T after the statics are recomputed, as they are after every client command.
    QString ptOf(const Server_Card *card)
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        return card->getPT();
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

TEST(ManaEachColorAbilityTest, ParsesTheSelectorAndRefusesOtherSpecialForms)
{
    rules::CardScript bloom = rules::CardScript::parse(
        "Name:B\nTypes:Creature\nA:AB$ Mana | Cost$ T | Produced$ Special EachColorAmong_Valid Permanent.YouCtrl\n");
    const auto abilities = rules::manaAbilities(bloom.faces.first());
    ASSERT_EQ(abilities.size(), 1);
    EXPECT_TRUE(abilities[0].eachColor);
    EXPECT_TRUE(abilities[0].isSupported());
    rules::CardScript crafted = rules::CardScript::parse(
        "Name:C\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ Special EachColorAmong_ExiledWith\n");
    const auto other = rules::manaAbilities(crafted.faces.first());
    ASSERT_EQ(other.size(), 1);
    EXPECT_FALSE(other[0].eachColor);
    EXPECT_FALSE(other[0].isSupported());
}

TEST_F(ManaTest, AddsOneManaOfEachColourAmongMyPermanentsAndUndoRestores)
{
    startGame();
    Server_Card *bloom = put(players[0], "Test Bloom"); // green
    bloom->setSummoningSick(false);
    put(players[0], "Test Red");
    put(players[0], "Test Blue");
    put(players[0], "Test Rock"); // colourless: adds nothing
    put(players[1], "Test Red");  // not mine
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], bloom, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[0], "w"), 0);
    EXPECT_EQ(pool(players[0], "b"), 0);
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_TRUE(bloom->getTapped());
    GameEventStorage undo;
    EXPECT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(bloom->getTapped());
}

TEST_F(ManaTest, TheSelectorLimitsWhichPermanentsCount)
{
    startGame();
    Server_Card *elder = put(players[0], "Test Elder"); // colourless creature
    elder->setSummoningSick(false);
    Server_Card *rock = put(players[0], "Test Rock");
    put(players[0], "Test Blue");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], elder, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
    (void)rock;
}

TEST_F(ManaTest, UnsupportedSpecialFormStaysManual)
{
    startGame();
    Server_Card *exiled = put(players[0], "Test Exiled");
    GameEventStorage ges;
    EXPECT_NE(tap(players[0], exiled, ges).code, Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_FALSE(exiled->getTapped());
}
} // namespace

/// COLORS-AMONG: `Count$Valid <sel>$Colors` (how many colours the matching permanents have) feeds a P/T static, and the
/// tap adds exactly those colours with no choice to make (the client must not offer a wheel of all five).
TEST_F(ManaTest, ColorsAmongPermanentsFeedsThePtStaticAndTheTapAddsOnlyThoseColours)
{
    startGame();
    Server_Card *elder = put(players[0], "Test Faeburrow"); // green and white
    elder->setSummoningSick(false);
    EXPECT_EQ(ptOf(elder), "2/2");
    put(players[1], "Test Blue"); // not mine: the opponent's colours do not count
    Server_Card *red = put(players[0], "Test Red");
    EXPECT_EQ(ptOf(elder), "3/3");
    put(players[0], "Test Rock"); // colourless: no change
    EXPECT_EQ(ptOf(elder), "3/3");
    GameEventStorage ges;
    const Tapped tapped = tap(players[0], elder, ges);
    EXPECT_EQ(tapped.code, Response::RespOk);
    EXPECT_FALSE(tapped.response.needs_choice());
    EXPECT_EQ(tapped.response.options_size(), 0);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(totalPool(players[0]), 3);
    (void)red;
}

TEST_F(ManaTest, ColorsAmongCountDropsWhenThePermanentLeaves)
{
    startGame();
    Server_Card *elder = put(players[0], "Test Faeburrow");
    Server_Card *blue = put(players[0], "Test Blue");
    EXPECT_EQ(ptOf(elder), "3/3");
    GameEventStorage ges;
    CardToMove move;
    move.set_card_id(blue->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(ptOf(elder), "2/2");
}

/// The real Faeburrow Elder script, read from the Forge cardsfolder.
TEST_F(ManaTest, RealFaeburrowElderScript)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile f(folder + "/f/faeburrow_elder.txt");
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    QString text = QString::fromUtf8(f.readAll());
    text.replace("Name:Faeburrow Elder", "Name:Test Faeburrow");
    server.library.addScript("f/real_faeburrow.txt", text);
    startGame();
    Server_Card *elder = put(players[0], "Test Faeburrow");
    elder->setSummoningSick(false);
    EXPECT_EQ(ptOf(elder), "2/2");
    put(players[0], "Test Blue");
    EXPECT_EQ(ptOf(elder), "3/3");
    GameEventStorage ges;
    const Tapped tapped = tap(players[0], elder, ges);
    EXPECT_EQ(tapped.code, Response::RespOk);
    EXPECT_FALSE(tapped.response.needs_choice());
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(totalPool(players[0]), 3);
}
