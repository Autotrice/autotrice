/** @file t8_005_selector_terms_x_binding_combat_groups_shares_test.cpp
 *  @brief SELX: X and named-value stat tests in ValidTgts and the combat group handlers (PumpAll, TapAll,
 *         UntapAll, DamageAll, PutCounterAll), on the check side and at resolve. Made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"big_bear", "Name:Test Big Bear\nManaCost:2 G G\nTypes:Creature Bear\nPT:4/4\n"},
    // SELX: a PutCounterAll whose selector reads SVar X (toughnessLTX): only the card with toughness < 3 matches.
    {"weak_counter",
     "Name:Test Weak Counter\nManaCost:0\nTypes:Artifact\n"
     "A:AB$ PutCounterAll | Cost$ 0 | ValidCards$ Creature.YouCtrl+toughnessLTX | CounterType$ P1P1 | CounterNum$ 1\n"
     "SVar:X:Number$3\n"},
    // The same link with an SVar the count parser cannot read: the checker keeps it manual.
    {"manual_counter",
     "Name:Test Manual Counter\nManaCost:0\nTypes:Artifact\n"
     "A:AB$ PutCounterAll | Cost$ 0 | ValidCards$ Creature.YouCtrl+toughnessLTX | CounterType$ P1P1 | CounterNum$ 1\n"
     "SVar:X:Madeup$Thing\n"},
    // SELX: TapAll reads powerLEX; only the 2/2 (power 2 <= 2) is tapped.
    {"tap_weak", "Name:Test Tap Weak\nManaCost:0\nTypes:Artifact\n"
                 "A:AB$ TapAll | Cost$ 0 | ValidCards$ Creature.YouCtrl+powerLEX\n"
                 "SVar:X:Number$2\n"},
    // SELX: a targeted ChangeZone whose ValidTgts reads cmcLEY (Y is a plain number here).
    {"y_return", "Name:Test Y Return\nManaCost:1 B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | ValidTgts$ Creature.cmcLEY | Origin$ Graveyard | Destination$ Battlefield\n"
                 "SVar:Y:Number$3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    int count = 0;
    for (const auto &[path, text] : kScripts) {
        const QString name = QString::fromUtf8(text).section(QLatin1Char(':'), 1, 1).section(QLatin1Char('\n'), 0, 0);
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
            ++count;
        }
    }
    for (; count < 30; ++count) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The reason of a RESOLVE_REFUSED notice in @p ges, for diagnosing a failed resolve.
QString refusalReason(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(notice.reason());
            }
        }
    }
    return {};
}

class T8005SelectorTermsXBindingCombatGroupsSharesTest : public ::testing::Test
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
        keepAllOpeningHands(game);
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
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode activate(Server_Card *card, GameEventStorage &ges, int abilityIndex = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(abilityIndex);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Server_Card *stackTop()
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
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

    static int countersOf(const Server_Card *card, const char *forge)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(forge)));
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

// SELX: the Valid group's allowlist now covers every combat group API whose handler binds the selector's variable.
TEST_F(T8005SelectorTermsXBindingCombatGroupsSharesTest, GroupHandlersBindXForEveryCombatGroup)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Number$3")}};
    const QList<QString> links = {
        QStringLiteral("SP$ PumpAll | ValidCards$ Creature.YouCtrl+powerLTX | NumAtt$ +1"),
        QStringLiteral("SP$ TapAll | ValidCards$ Creature.YouCtrl+powerLTX"),
        QStringLiteral("SP$ UntapAll | ValidCards$ Creature.YouCtrl+powerLTX"),
        QStringLiteral("SP$ DamageAll | ValidCards$ Creature.YouCtrl+powerLTX | NumDmg$ 1"),
        QStringLiteral("DB$ PutCounterAll | ValidCards$ Creature.YouCtrl+toughnessLTX | CounterType$ P1P1 | "
                       "CounterNum$ 1"),
    };
    for (const QString &text : links) {
        const rules::ScriptAbility link = rules::ScriptAbility::parse(text);
        EXPECT_EQ(checkAbilityLink(link, false, &svars), QStringList{}) << text.toStdString();
        // Without the SVars the variable can't be read: the link stays manual.
        EXPECT_FALSE(checkAbilityLink(link).isEmpty()) << text.toStdString();
    }
}

TEST_F(T8005SelectorTermsXBindingCombatGroupsSharesTest, GroupHandlersRefuseAnUnreadableVariable)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Madeup$Thing")}};
    const rules::ScriptAbility link =
        rules::ScriptAbility::parse(QStringLiteral("SP$ TapAll | ValidCards$ Creature.YouCtrl+powerLTX"));
    const QStringList reasons = checkAbilityLink(link, false, &svars);
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:powerLTX"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// SELX: ValidTgts reads Y and named SVars like X, through the same shared selector reader.
TEST_F(T8005SelectorTermsXBindingCombatGroupsSharesTest, ValidTgtsBindsYAndNamedValues)
{
    const rules::ScriptAbility yLink =
        rules::ScriptAbility::parse(QStringLiteral("SP$ ChangeZone | ValidTgts$ Creature.cmcLEY | Origin$ "
                                                   "Graveyard | Destination$ Battlefield"));
    EXPECT_EQ(checkAbilityLink(yLink, false, nullptr), QStringList{});
    const QMap<QString, QString> ySvars{{QStringLiteral("Y"), QStringLiteral("Number$3")}};
    EXPECT_EQ(checkAbilityLink(yLink, false, &ySvars), QStringList{});
    const QMap<QString, QString> badSvars{{QStringLiteral("Y"), QStringLiteral("Madeup$Thing")}};
    EXPECT_FALSE(checkAbilityLink(yLink, false, &badSvars).isEmpty());

    const rules::ScriptAbility namedLink =
        rules::ScriptAbility::parse(QStringLiteral("SP$ ChangeZone | ValidTgts$ Creature.cmcLEFoo | Origin$ "
                                                   "Graveyard | Destination$ Battlefield"));
    const QMap<QString, QString> namedSvars{{QStringLiteral("Foo"), QStringLiteral("Number$2")}};
    EXPECT_EQ(checkAbilityLink(namedLink, false, &namedSvars), QStringList{});
}

TEST_F(T8005SelectorTermsXBindingCombatGroupsSharesTest, PutCounterAllBindsXAndUndoReverses)
{
    startGame();
    Server_Card *setter = put(players[0], QStringLiteral("Test Weak Counter"));
    Server_Card *small = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *big = put(players[0], QStringLiteral("Test Big Bear"));
    ASSERT_NE(setter, nullptr);
    ASSERT_NE(small, nullptr);
    ASSERT_NE(big, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(setter, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    // X is 3: toughness 2 < 3 gets a counter, toughness 4 does not.
    EXPECT_EQ(countersOf(small, "P1P1"), 1);
    EXPECT_EQ(countersOf(big, "P1P1"), 0);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countersOf(small, "P1P1"), 0);
}

TEST_F(T8005SelectorTermsXBindingCombatGroupsSharesTest, TapAllBindsXAndUndoUntaps)
{
    startGame();
    Server_Card *tapper = put(players[0], QStringLiteral("Test Tap Weak"));
    Server_Card *small = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *big = put(players[0], QStringLiteral("Test Big Bear"));
    ASSERT_NE(tapper, nullptr);
    ASSERT_NE(small, nullptr);
    ASSERT_NE(big, nullptr);

    GameEventStorage activated;
    ASSERT_EQ(activate(tapper, activated), Response::RespOk);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], stackTop(), resolved), Response::RespOk) << refusalReason(resolved).toStdString();

    // X is 2: power 2 <= 2 is tapped, power 4 is not.
    EXPECT_TRUE(small->getTapped());
    EXPECT_FALSE(big->getTapped());

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_FALSE(small->getTapped());
}

TEST_F(T8005SelectorTermsXBindingCombatGroupsSharesTest, ValidTgtsBindsYAtResolve)
{
    startGame();
    Server_Card *yard = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(yard, nullptr);
    CAST(spell, QStringLiteral("Test Y Return"), players[0]);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::GRAVE);
    arrow.set_target_card_id(yard->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);

    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], spell, resolved), Response::RespOk) << refusalReason(resolved).toStdString();
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(yard));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(yard));
}

TEST_F(T8005SelectorTermsXBindingCombatGroupsSharesTest, ValidTgtsYRefusesACardOverTheValue)
{
    startGame();
    // Mana value 4 is over Y = 3, so it is not a legal target.
    Server_Card *big = put(players[0], QStringLiteral("Test Big Bear"), ZoneNames::GRAVE);
    ASSERT_NE(big, nullptr);
    CAST(spell, QStringLiteral("Test Y Return"), players[0]);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::GRAVE);
    arrow.set_target_card_id(big->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    // An arrow may be drawn anywhere; the target is judged when the spell resolves.
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    GameEventStorage resolved;
    EXPECT_NE(resolve(players[0], spell, resolved), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(big));
}

TEST_F(T8005SelectorTermsXBindingCombatGroupsSharesTest, AutomationOffLeavesTheGroupEffectManual)
{
    startGame(false, false);
    Server_Card *setter = put(players[0], QStringLiteral("Test Weak Counter"));
    Server_Card *small = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(setter, nullptr);
    ASSERT_NE(small, nullptr);

    GameEventStorage activated;
    const Response::ResponseCode activatedCode = activate(setter, activated);
    GameEventStorage resolved;
    const Response::ResponseCode resolvedCode =
        activatedCode == Response::RespOk ? resolve(players[0], stackTop(), resolved) : activatedCode;
    EXPECT_NE(resolvedCode, Response::RespOk);
    EXPECT_EQ(countersOf(small, "P1P1"), 0);
}

} // namespace
