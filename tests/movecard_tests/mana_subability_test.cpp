/** @file mana_subability_test.cpp
 *  @brief `SubAbility$` shapes on mana abilities beyond plain riders: depletion lands sacrificed with their last
 *         counter, either/or halves picked by the board, and a delayed trigger set up with the mana. Made-up cards.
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mine", "Name:Test Mine\nTypes:Land\n"
             "A:AB$ Mana | Cost$ T SubCounter<1/MINING> | Produced$ Any | SubAbility$ DBSac\n"
             "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | ConditionPresent$ Card.Self+counters_EQ0_MINING\n"},
    {"caverns", "Name:Test Caverns\nTypes:Land\n"
                "A:AB$ Mana | Cost$ T | Produced$ C | ConditionCheckSVar$ N | ConditionSVarCompare$ EQ0 | "
                "SubAbility$ DBMana\n"
                "SVar:DBMana:DB$ Mana | Produced$ Any | ConditionCheckSVar$ N | ConditionSVarCompare$ GE1\n"
                "SVar:N:Count$CardCounters.LUCK\n"},
    {"lens", "Name:Test Lens\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ Any | SubAbility$ Later\n"
             "SVar:Later:DB$ DelayedTrigger | NextTurn$ True | Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | "
             "Execute$ Cantrip\n"
             "SVar:Cantrip:DB$ Draw | Defined$ You\n"},
    {"chosen_halves", "Name:Test Chosen Halves\nTypes:Land\n"
                      "A:AB$ Mana | Cost$ T | Produced$ C | ConditionCheckSVar$ N | ConditionSVarCompare$ EQ0 | "
                      "SubAbility$ DBMana\n"
                      "SVar:DBMana:DB$ Mana | Produced$ Chosen | ConditionCheckSVar$ N | ConditionSVarCompare$ GE1\n"
                      "SVar:N:Count$CardCounters.LUCK\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mine", "Test Caverns", "Test Lens", "Test Chosen Halves"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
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

Server_CardZone *zoneOf(Server_Player *player, const char *name)
{
    return player->getZones().value(name, nullptr);
}

rules::ManaAbility parsed(const QString &text)
{
    return rules::manaAbilities(rules::CardScript::parse(text).faces[0]).value(0);
}

QString scriptOf(const char *path)
{
    for (const auto &[name, text] : kScripts) {
        if (QLatin1String(name) == QLatin1String(path)) {
            return QString::fromLatin1(text);
        }
    }
    return {};
}

TEST(ManaSubAbilityParseTest, DepletionHalvesAndDelayedRidersAreSupported)
{
    const rules::ManaAbility mine = parsed(scriptOf("mine"));
    EXPECT_TRUE(mine.isSupported()) << mine.unsupported.join(",").toStdString();
    EXPECT_TRUE(mine.sacrificesWhenEmpty);
    const rules::ManaAbility caverns = parsed(scriptOf("caverns"));
    EXPECT_TRUE(caverns.isSupported()) << caverns.unsupported.join(",").toStdString();
    EXPECT_EQ(caverns.fixed, QStringLiteral("C"));
    ASSERT_NE(caverns.upgraded, nullptr);
    EXPECT_TRUE(caverns.upgraded->choose);
    const rules::ManaAbility lens = parsed(scriptOf("lens"));
    EXPECT_TRUE(lens.isSupported()) << lens.unsupported.join(",").toStdString();
    EXPECT_EQ(lens.riderSvar, QStringLiteral("Later"));
}

TEST(ManaSubAbilityParseTest, OtherShapesStayManual)
{
    // The counter that gates the sacrifice is not the one the cost removes.
    QString mine = scriptOf("mine");
    mine.replace(QStringLiteral("EQ0_MINING"), QStringLiteral("EQ0_CHARGE"));
    EXPECT_FALSE(parsed(mine).isSupported());
    // The halves overlap, so they are not either/or.
    QString caverns = scriptOf("caverns");
    caverns.replace(QStringLiteral("GE1"), QStringLiteral("GE0"));
    EXPECT_FALSE(parsed(caverns).isSupported());
    // Extra conditions on an exclusive-halves ability are checked rather than dropped.
    QString gated = scriptOf("caverns");
    gated.replace(QStringLiteral("Produced$ C"), QStringLiteral("Produced$ C | IsPresent$ Card.unknownProp"));
    EXPECT_FALSE(parsed(gated).isSupported());
}

TEST_F(ManaTest, DepletionLandIsSacrificedWithItsLastCounterAndUndoBringsItBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Mine");
    mine->setCounterByType(QStringLiteral("MINING"), 2, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], mine, ges, 0, {"G"}).code, Response::RespOk);
    EXPECT_TRUE(zoneOf(players[0], ZoneNames::GRAVE)->getCards().isEmpty()); // one counter left
    mine->setAttribute(AttrTapped, QStringLiteral("0"), nullptr);
    GameEventStorage last;
    EXPECT_EQ(tap(players[0], mine, last, 0, {"G"}).code, Response::RespOk);
    EXPECT_EQ(zoneOf(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(pool(players[0], "g"), 2);

    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_TRUE(zoneOf(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(pool(players[0], "g"), 1);
    Server_Card *back = nullptr;
    for (Server_Card *card : zoneOf(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QStringLiteral("Test Mine")) {
            back = card;
        }
    }
    ASSERT_NE(back, nullptr);
    EXPECT_FALSE(back->getTapped());
    EXPECT_EQ(back->getCounters().value(back->counterIdForType(QStringLiteral("MINING")), 0), 1);
}

TEST_F(ManaTest, TheBoardPicksWhichHalfProduces)
{
    startGame();
    Server_Card *caverns = put(players[0], "Test Caverns");
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], caverns, ges).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    caverns->setAttribute(AttrTapped, QStringLiteral("0"), nullptr);
    caverns->setCounterByType(QStringLiteral("LUCK"), 1, nullptr);
    GameEventStorage lucky;
    EXPECT_EQ(tap(players[0], caverns, lucky, 0, {"U"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[0], "x"), 1);

    // Upgraded half flags beyond fixed/choose/options/amount (such as Chosen) are preserved when applied.
    Server_Card *chosen = put(players[0], "Test Chosen Halves");
    chosen->setCounterByType(QStringLiteral("LUCK"), 1, nullptr);
    chosen->setChosenColor(QStringLiteral("Red"));
    GameEventStorage red;
    EXPECT_EQ(tap(players[0], chosen, red, 0, {"R"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
}

TEST_F(ManaTest, DelayedTriggerRiderIsSetUpAndUndoRemovesIt)
{
    startGame();
    Server_Card *lens = put(players[0], "Test Lens");
    const int before = game->getEffectStatics().size();
    GameEventStorage ges;
    EXPECT_EQ(tap(players[0], lens, ges, 0, {"R"}).code, Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(game->getEffectStatics().size(), before + 1);
    EXPECT_TRUE(zoneOf(players[0], ZoneNames::STACK)->getCards().isEmpty());
    GameEventStorage undone;
    EXPECT_EQ(undoMana(players[0], undone), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), before);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

} // namespace
