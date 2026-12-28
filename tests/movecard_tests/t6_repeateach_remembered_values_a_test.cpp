/** @file t6_repeateach_remembered_values_a_test.cpp
 *  @brief t6-repeateach-remembered-values-a: an inner link of a RepeatEach whose Defined/ValidCards/Choices/
 *         ChangeType names Remembered reads the iteration object: over players the pass frames its player as the
 *         remembered one (`RememberedPlayerCtrl`, `IsRemembered`), over cards its card.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <functional>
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

const char *kDamageAllScript = "Name:Test Repeat Damage\nManaCost:1 U\nTypes:Sorcery\n"
                               "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBBody\n"
                               "SVar:DBBody:DB$ DamageAll | ValidCards$ Creature.RememberedPlayerCtrl | NumDmg$ 2\n";
const char *kCounterAllScript =
    "Name:Test Repeat Counter\nManaCost:1 U\nTypes:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBBody\n"
    "SVar:DBBody:DB$ PutCounterAll | ValidCards$ Creature.RememberedPlayerCtrl | CounterType$ P1P1 | CounterNum$ 1\n";
const char *kTapAllScript = "Name:Test Repeat Tap\nManaCost:1 U\nTypes:Sorcery\n"
                            "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBBody\n"
                            "SVar:DBBody:DB$ TapAll | ValidCards$ Creature.RememberedPlayerCtrl\n";
const char *kDestroyAllScript = "Name:Test Repeat Destroy\nManaCost:1 U\nTypes:Sorcery\n"
                                "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBBody\n"
                                "SVar:DBBody:DB$ DestroyAll | ValidCards$ Creature.RememberedPlayerCtrl\n";
const char *kSacrificeAllScript = "Name:Test Repeat Sacrifice\nManaCost:1 U\nTypes:Sorcery\n"
                                  "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBBody\n"
                                  "SVar:DBBody:DB$ SacrificeAll | ValidCards$ Creature.RememberedPlayerCtrl\n";
const char *kChangeAllScript = "Name:Test Repeat Bounce\nManaCost:1 U\nTypes:Sorcery\n"
                               "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBBody\n"
                               "SVar:DBBody:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Hand | ChangeType$ "
                               "Creature.RememberedPlayerCtrl\n";
const char *kProtectAllScript = "Name:Test Repeat Protect\nManaCost:1 U\nTypes:Sorcery\n"
                                "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBBody\n"
                                "SVar:DBBody:DB$ ProtectionAll | ValidCards$ Creature.RememberedPlayerCtrl | Gains$ "
                                "red\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"repeat_pump", kPumpScript},
    {"repeat_choose", kChooseScript},
    {"repeat_discard", kDiscardScript},
    {"repeat_discard_simple", kDiscardSimpleScript},
    {"repeat_is_remembered", kIsRememberedScript},
    {"repeat_change", kChangeScript},
    {"repeat_damage", kDamageAllScript},
    {"repeat_counter", kCounterAllScript},
    {"repeat_tap", kTapAllScript},
    {"repeat_destroy", kDestroyAllScript},
    {"repeat_sacrifice", kSacrificeAllScript},
    {"repeat_bounce", kChangeAllScript},
    {"repeat_protect", kProtectAllScript},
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
    for (const char *name : {"Test Repeat Damage", "Test Repeat Counter", "Test Repeat Tap", "Test Repeat Destroy",
                             "Test Repeat Sacrifice", "Test Repeat Bounce", "Test Repeat Protect"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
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
    // #2527: each of these is resolved in a game below, not only read.
    for (const char *script : {kPumpScript, kChangeScript, kDamageAllScript, kCounterAllScript, kTapAllScript,
                               kDestroyAllScript, kSacrificeAllScript, kChangeAllScript}) {
        EXPECT_TRUE(supported(script)) << script << ": " << reasonsOf(script).toStdString();
    }
}

/// Every mass body acts on the creatures of the two opponents the loop passes over, and never on the caster's.
TEST_F(T6RepeateachRememberedValuesATest, MassBodiesActOnlyOnTheIterationPlayersCreatures)
{
    startGame();
    struct Case
    {
        const char *spell;
        std::function<bool(Server_Player *, Server_Card *)> hit;
    };
    const auto left = [](Server_Player *owner, Server_Card *card) {
        return !zone(owner, ZoneNames::TABLE)->getCards().contains(card);
    };
    const Case cases[] = {
        {"Test Repeat Pump",
         [this](Server_Player *owner, Server_Card *card) {
             const auto buffs = game->getEotBuffs(); // the P/T text itself is only sent by a whole game command
             return std::any_of(buffs.cbegin(), buffs.cend(), [&](const EndOfTurnBuff &buff) {
                 return buff.targetPlayerId == owner->getPlayerId() && buff.targetCardId == card->getId() &&
                        buff.addPower == 1 && buff.addToughness == 1;
             });
         }},
        {"Test Repeat Protect",
         [this](Server_Player *owner, Server_Card *card) {
             const auto buffs = game->getEotBuffs();
             return std::any_of(buffs.cbegin(), buffs.cend(), [&](const EndOfTurnBuff &buff) {
                 return buff.targetPlayerId == owner->getPlayerId() && buff.targetCardId == card->getId() &&
                        buff.addKeywords.contains(QStringLiteral("Protection:Card.Red"));
             });
         }},
        {"Test Repeat Counter", [](Server_Player *, Server_Card *card) { return !card->getCounters().isEmpty(); }},
        {"Test Repeat Tap", [](Server_Player *, Server_Card *card) { return card->getTapped(); }},
        {"Test Repeat Damage", left},
        {"Test Repeat Destroy", left},
        {"Test Repeat Sacrifice", left},
        {"Test Repeat Bounce", left},
    };
    for (const Case &each : cases) {
        Server_Card *bears[3] = {};
        for (int i = 0; i < 3; ++i) {
            bears[i] = put(players[i], QStringLiteral("Test Bear"));
            ASSERT_NE(bears[i], nullptr);
        }
        Server_Card *spell = put(players[0], QString::fromLatin1(each.spell), ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk)
            << each.spell << ": " << noticeText(ges).toStdString();
        EXPECT_FALSE(each.hit(players[0], bears[0])) << each.spell << ": the caster is no opponent";
        EXPECT_TRUE(each.hit(players[1], bears[1])) << each.spell;
        EXPECT_TRUE(each.hit(players[2], bears[2])) << each.spell;
        GameEventStorage undone;
        ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk) << each.spell;
        EXPECT_TRUE(game->getEotBuffs().isEmpty()) << each.spell;
        for (int i = 0; i < 3; ++i) {
            const auto cards = zone(players[i], ZoneNames::TABLE)->getCards();
            EXPECT_EQ(std::count_if(cards.cbegin(), cards.cend(),
                                    [](const Server_Card *card) {
                                        return card->getName() == QLatin1String("Test Bear") && !card->getTapped() &&
                                               card->getCounters().isEmpty();
                                    }),
                      1)
                << each.spell << ": undo puts player " << i << "'s bear back";
            for (Server_Card *card : cards) {
                CardToMove move;
                move.set_card_id(card->getId());
                GameEventStorage moved;
                ASSERT_EQ(players[i]->moveCard(moved, zone(players[i], ZoneNames::TABLE), {&move},
                                               zone(players[i], ZoneNames::EXILE), 0, 0),
                          Response::RespOk);
            }
        }
    }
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
