/** @file mana_replacement_gate_test.cpp
 *  @brief MANA-PRODUCE-GATE: an `Event$ ProduceMana` line that could apply to a tap for mana stops the automation (no
 *         tap, no mana, nothing paid); a line its own filters rule out changes nothing. Made-up cards, 3 players.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp when grouped in MOVECARD_GROUPED_TESTS.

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"twin", "Name:Test Twin\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"ritual", "Name:Test Ritual\nManaCost:B\nTypes:Instant\nA:SP$ Mana | Produced$ B | Amount$ 3\n"},
    {"taint", "Name:Test Taint\nTypes:Enchantment\n"
              "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ DBB\n"
              "SVar:DBB:DB$ ReplaceMana | ReplaceType$ B\n"},
    {"taintmountain", "Name:Test Taint Mountain\nTypes:Enchantment\n"
                      "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Mountain | ReplaceWith$ DBB\n"
                      "SVar:DBB:DB$ ReplaceMana | ReplaceType$ B\n"},
    {"taintmine", "Name:Test Taint Mine\nTypes:Enchantment\n"
                  "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land.YouCtrl | ValidActivator$ You | "
                  "ReplaceWith$ DBB\nSVar:DBB:DB$ ReplaceMana | ReplaceType$ B\n"},
    {"taintbig", "Name:Test Taint Big\nTypes:Enchantment\n"
                 "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Permanent | ManaAmount$ GE2 | "
                 "ReplaceWith$ DBB\nSVar:DBB:DB$ ReplaceMana | ReplaceType$ B\n"},
    {"taintgrave", "Name:Test Taint Grave\nTypes:Enchantment\n"
                   "R:Event$ ProduceMana | ActiveZones$ Graveyard | ValidCard$ Land | ReplaceWith$ DBB\n"
                   "SVar:DBB:DB$ ReplaceMana | ReplaceType$ B\n"},
    {"taintspell", "Name:Test Taint Spell\nTypes:Enchantment\n"
                   "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidSA$ Spell | ReplaceWith$ DBB\n"
                   "SVar:DBB:DB$ ReplaceMana | ReplaceType$ B\n"},
    {"taintodd", "Name:Test Taint Odd\nTypes:Enchantment\n"
                 "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | Strange$ Thing | ReplaceWith$ DBB\n"
                 "SVar:DBB:DB$ ReplaceMana | ReplaceType$ B\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Twin", "Test Ritual", "Test Taint", "Test Taint Mountain", "Test Taint Mine", "Test Taint Big",
          "Test Taint Grave", "Test Taint Spell", "Test Taint Odd"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Mountain", "main");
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

class ManaGateTest : public ::testing::Test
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
        ResponseContainer rc(0);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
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



bool isTapped(const Server_Card *card)
{
    return card->getTapped();
}

TEST(ManaGateParseTest, ProduceManaIsNotInertAndKeepsItsFilters)
{
    rules::CardFace face;
    face.svars.insert("X", "DB$ ReplaceMana | ReplaceType$ B");
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(
        face, rules::ScriptAbility::parse("Event$ ProduceMana | ValidCard$ Land.YouCtrl | ValidActivator$ You | "
                                          "ManaAmount$ GE2 | ReplaceWith$ X"));
    EXPECT_FALSE(spec.isInert());
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::ManaProduceLine);
    EXPECT_TRUE(spec.events & rules::ReplacementSpec::ManaEvent);
    EXPECT_TRUE(spec.manaProduce.present);
    EXPECT_TRUE(spec.manaProduce.hasValidCard);
    EXPECT_EQ(spec.manaProduce.activator, rules::ReplacementSpec::ManaProduce::You);
    EXPECT_TRUE(spec.manaProduce.hasAmount);
    EXPECT_FALSE(spec.manaProduce.unreadable);
    // A line whose body the server can't read stays manual.
    EXPECT_EQ(rules::ReplacementSpec::parse(face, rules::ScriptAbility::parse("Event$ ProduceMana | ReplaceWith$ Missing"))
                  .kind,
              rules::ReplacementSpec::Unsupported);
    const rules::ReplacementSpec odd = rules::ReplacementSpec::parse(
        face, rules::ScriptAbility::parse("Event$ ProduceMana | ValidCard$ Land | Mystery$ 1 | ReplaceWith$ X"));
    EXPECT_TRUE(odd.manaProduce.unreadable);
    // Only GameLoss and GameWin stay inert; LoseMana is retired from the inert set.
    EXPECT_FALSE(
        rules::ReplacementSpec::parse(face, rules::ScriptAbility::parse("Event$ LoseMana | ReplaceWith$ X")).isInert());
    EXPECT_TRUE(rules::ReplacementSpec::parse(face, rules::ScriptAbility::parse("Event$ GameLoss | Layer$ CantHappen"))
                    .isInert());
}

TEST_F(ManaGateTest, NoReplacementLineMeansTheTapWorks)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    EXPECT_TRUE(isTapped(forest));
    EXPECT_EQ(pool(players[0], "g"), 1);
}

TEST_F(ManaGateTest, ALineThatAppliesChangesTheMana)
{
    startGame();
    put(players[1], "Test Taint"); // another player's permanent: it affects every land
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    EXPECT_TRUE(isTapped(forest));
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(pool(players[0], "g"), 0);
    // Leaving the permanent frees the tap again (no state is kept).
    GameEventStorage ges2;
    Server_Card *taint = nullptr;
    for (Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        taint = c;
    }
    CardToMove move;
    move.set_card_id(taint->getId());
    ASSERT_EQ(players[1]->moveCard(ges2, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    Server_Card *second = put(players[0], "Forest");
    GameEventStorage ges3;
    EXPECT_EQ(tap(players[0], second, ges3).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
}

TEST_F(ManaGateTest, TheLinesOwnValidCardDecidesWhichLandsItChanges)
{
    startGame();
    put(players[2], "Test Taint Mountain");
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *mountain = put(players[0], "Mountain");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    GameEventStorage ges2;
    EXPECT_EQ(tap(players[0], mountain, ges2).code, Response::RespOk);
    EXPECT_TRUE(isTapped(mountain));
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaGateTest, ValidActivatorYouLeavesOtherPlayersLandsAlone)
{
    startGame();
    put(players[1], "Test Taint Mine");
    Server_Card *mine = put(players[1], "Forest");
    Server_Card *theirs = put(players[0], "Forest");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], theirs, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    GameEventStorage ges2;
    EXPECT_EQ(tap(players[1], mine, ges2).code, Response::RespOk);
    EXPECT_TRUE(isTapped(mine));
    EXPECT_EQ(pool(players[1], "b"), 1);
}

TEST_F(ManaGateTest, ManaAmountFilterSeparatesOneManaFromTwo)
{
    startGame();
    put(players[2], "Test Taint Big");
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *twin = put(players[0], "Test Twin");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    GameEventStorage ges2;
    EXPECT_EQ(tap(players[0], twin, ges2).code, Response::RespOk);
    EXPECT_TRUE(isTapped(twin));
    EXPECT_EQ(pool(players[0], "b"), 2);
    EXPECT_EQ(pool(players[0], "x"), 0);
}

TEST_F(ManaGateTest, InactiveSpellOnlyAndUnreadableLines)
{
    startGame();
    put(players[1], "Test Taint Grave");   // ActiveZones$ Graveyard: not active on the battlefield
    put(players[1], "Test Taint Spell");   // ValidSA$ Spell: a spell's mana, not a mana ability
    Server_Card *forest = put(players[0], "Forest");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], forest, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    // A line with a parameter the server does not read could apply: refused.
    put(players[2], "Test Taint Odd");
    Server_Card *second = put(players[0], "Forest");
    GameEventStorage ges2;
    EXPECT_NE(tap(players[0], second, ges2).code, Response::RespOk);
    EXPECT_FALSE(isTapped(second));
}

TEST_F(ManaGateTest, TheAutoPayerCountsAReplaceableSourceButNotAnUnreadableOne)
{
    startGame();
    Server_Card *forest = put(players[0], "Forest");
    Server_Card *mountain = put(players[0], "Mountain");
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(mountain, nullptr);
    const rules::CardScriptLibrary *library = server.getCardScriptLibrary();
    EXPECT_EQ(ManaTapper(game, players[0], *library).sources(nullptr).size(), 2);
    put(players[1], "Test Taint Mountain"); // readable: the Mountain can still be tapped (for B)
    EXPECT_EQ(ManaTapper(game, players[0], *library).sources(nullptr).size(), 2);
    put(players[2], "Test Taint Odd"); // unreadable: check() would refuse the Forest too
    EXPECT_TRUE(ManaTapper(game, players[0], *library).sources(nullptr).isEmpty());
}

TEST_F(ManaGateTest, ASpellsManaIsNotHeld)
{
    startGame();
    put(players[1], "Test Taint");
    Server_Card *spell = put(players[0], "Test Ritual", ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges2), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 3);
}
} // namespace
