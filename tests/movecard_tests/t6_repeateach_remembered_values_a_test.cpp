/** @file t6_repeateach_remembered_values_a_test.cpp
 *  @brief t6-repeateach-remembered-values-a: an inner link of a RepeatEach whose Defined/ValidCards/Choices/
 *         ChangeType names Remembered reads the iteration object: over players the pass frames its player as the
 *         remembered one (`RememberedPlayerCtrl`, `IsRemembered`), over cards its card.
 *         Uses made-up scripts only.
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
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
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

class QuietRng : public RNG_Abstract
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// Over players the pass frames its player as the remembered one; over cards, the iteration card.
const char *kPumpScript = "Name:Test Repeat Pump\nManaCost:1 U\nTypes:Sorcery\n"
                          "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBPumpAll\n"
                          "SVar:DBPumpAll:DB$ PumpAll | ValidCards$ Creature.RememberedPlayerCtrl | NumAtt$ +1 | "
                          "NumDef$ +1\n";
const char *kChooseScript =
    "Name:Test Repeat Choose\nManaCost:1 U\nTypes:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoose\n"
    "SVar:DBChoose:DB$ ChooseCard | Choices$ Permanent.nonLand+!RememberedPlayerCtrl+!IsRemembered | "
    "ChoiceZone$ Battlefield | Mandatory$ True\n";
const char *kDiscardScript =
    "Name:Test Repeat Discard\nManaCost:1 U\nTypes:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDiscard\n"
    "SVar:DBDiscard:DB$ Discard | Mode$ Defined | Defined$ Player.IsRemembered | DefinedCards$ ValidHand "
    "Card.!ChosenCard+nonLand+RememberedPlayerCtrl\n";
const char *kDiscardSimpleScript =
    "Name:Test Repeat Discard Simple\nManaCost:1 U\nTypes:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBDiscardSimple\n"
    "SVar:DBDiscardSimple:DB$ Discard | Mode$ Defined | Defined$ Player.IsRemembered | DefinedCards$ ValidHand "
    "Card.nonLand+RememberedPlayerCtrl\n";
const char *kChangeScript = "Name:Test Repeat Change\nManaCost:1 U\nTypes:Sorcery\n"
                            "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChange\n"
                            "SVar:DBChange:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ "
                            "Card.RememberedPlayerCtrl | DefinedPlayer$ Remembered | Chooser$ Remembered | "
                            "ChangeNum$ 1 | Mandatory$ True\n";

const char *kIsRememberedScript = "Name:Test Repeat IsRemembered\nManaCost:1 U\nTypes:Sorcery\n"
                                  "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBAsk\n"
                                  "SVar:DBAsk:DB$ ChooseCard | Choices$ Creature.IsRemembered | Mandatory$ True\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"repeat_pump", kPumpScript},
    {"repeat_choose", kChooseScript},
    {"repeat_discard", kDiscardScript},
    {"repeat_discard_simple", kDiscardSimpleScript},
    {"repeat_is_remembered", kIsRememberedScript},
    {"repeat_change", kChangeScript},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Repeat Pump", "main");
        deck.addCard("Test Repeat Choose", "main");
        deck.addCard("Test Repeat Discard", "main");
        deck.addCard("Test Repeat Discard Simple", "main");
        deck.addCard("Test Repeat IsRemembered", "main");
        deck.addCard("Test Repeat Change", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QString reasonsOf(const char *script)
{
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(script)).faces[0]);
    if (support.abilities.size() != 1) {
        return QStringLiteral("ability count %1").arg(support.abilities.size());
    }
    return support.abilities[0].reasons.join(QLatin1Char(','));
}

bool supported(const char *script)
{
    const rules::FaceSupport support =
        rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(script)).faces[0]);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

class T6RepeateachRememberedValuesATest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST(T6RepeateachRememberedValuesA, InnerSelectorLinksReadTheIterationPlayer)
{
    EXPECT_TRUE(supported(kDiscardScript)) << reasonsOf(kDiscardScript).toStdString();
    EXPECT_TRUE(supported(kIsRememberedScript)) << reasonsOf(kIsRememberedScript).toStdString();
}

TEST(T6RepeateachRememberedValuesA, ValidCardsAndChangeTypeReadTheIterationPlayer)
{
    // #2501 / #2527: the PumpAll and ChangeZone handlers read the pass's framed player into their card facts.
    EXPECT_TRUE(supported(kPumpScript)) << reasonsOf(kPumpScript).toStdString();
    EXPECT_TRUE(supported(kChangeScript)) << reasonsOf(kChangeScript).toStdString();
}

TEST_F(T6RepeateachRememberedValuesATest, PumpAllPumpsOnlyTheIterationPlayersCreatures)
{
    startGame();
    Server_Card *mine = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *theirs = put(players[1], QStringLiteral("Test Bear"));
    Server_Card *third = put(players[2], QStringLiteral("Test Bear"));
    ASSERT_TRUE(mine && theirs && third);
    const QString before = mine->getPT();
    Server_Card *spell = put(players[0], QStringLiteral("Test Repeat Pump"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(theirs->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(third->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(mine->getPT(), before) << "the caster is not an opponent, so its creature is not pumped";
}

TEST_F(T6RepeateachRememberedValuesATest, ChangeZonePicksFromEachIterationPlayersGraveyard)
{
    startGame();
    Server_Card *bears[3] = {};
    for (int i = 0; i < 3; ++i) {
        bears[i] = put(players[i], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
        ASSERT_NE(bears[i], nullptr);
    }
    Server_Card *spell = put(players[0], QStringLiteral("Test Repeat Change"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(zone(players[i], ZoneNames::HAND)->getCards().contains(bears[i]))
            << "player " << i << "'s only graveyard card is the forced pick";
    }
}

TEST(T6RepeateachRememberedValuesA, ChooseCardChoicesReadTheIterationPlayer)
{
    EXPECT_TRUE(supported(kChooseScript)) << reasonsOf(kChooseScript).toStdString();
}

} // namespace
