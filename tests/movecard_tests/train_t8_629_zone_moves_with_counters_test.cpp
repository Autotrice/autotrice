/** @file train_t8_629_zone_moves_with_counters_test.cpp
 *  @brief T8-629: zone moves that enter with counters of a fixed type: a targeted card returning from exile to the
 *  battlefield with counters (The Darkness Crystal), and a picked permanent exiled with a counter (The Master,
 *  Formed Anew). The server's planFromExile / planChosen already place the counters; these tests pin the reader.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"back", "Name:Test Back\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtZone$ Exile | WithCountersType$ P1P1 | "
             "WithCountersAmount$ 2 | Origin$ Exile | Destination$ Battlefield\n"},
    {"take", "Name:Test Take\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Hidden$ True | "
             "ChangeType$ Creature.YouCtrl | WithCountersType$ TAKEOVER\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Back", "Test Take"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 32; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class T8629Test : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    arrowToCard(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *spell, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Answers the prompt a resolve raised, if it raised one (the first option).
    static void answer(Server_Player *player, const GameEventStorage &asked)
    {
        const Event_PromptRequest request = requestOf(asked);
        if (request.prompt().options_size() == 0) {
            return;
        }
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(0);
        ResponseContainer rc(0);
        GameEventStorage done;
        ASSERT_EQ(player->cmdPromptResponse(reply, rc, done), Response::RespOk);
    }

    static Server_Card *find(Server_Player *player, const char *zone, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(zone)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    static int counterOn(const Server_Card *card, const QString &type)
    {
        return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(type));
    }
};

} // namespace

TEST(ZoneMovesWithCounters, TargetedExileCardReturnsWithCounters)
{
    EXPECT_TRUE(supported("ValidTgts$ Creature.ExiledWithSource | TgtZone$ Exile | Tapped$ True | "
                          "WithCountersType$ P1P1 | WithCountersAmount$ 2 | GainControl$ True | Origin$ Exile | "
                          "Destination$ Battlefield"));
    EXPECT_TRUE(supported("ValidTgts$ Creature.YouOwn | TgtZone$ Exile | WithCountersType$ P1P1 | Origin$ Exile | "
                          "Destination$ Battlefield"));
}

TEST(ZoneMovesWithCounters, TargetedExileCardWithCountersStillRefusesOtherShapes)
{
    // Counters only mean something on the battlefield (or in exile); a hand or graveyard destination stays manual.
    EXPECT_FALSE(supported("ValidTgts$ Creature | TgtZone$ Exile | WithCountersType$ P1P1 | Origin$ Exile | "
                           "Destination$ Hand"));
    // A keyword counter on a returning card, and a zero amount, are not read.
    EXPECT_FALSE(supported("ValidTgts$ Creature | TgtZone$ Exile | WithCountersType$ DECAYED | Origin$ Exile | "
                           "Destination$ Battlefield"));
    EXPECT_FALSE(supported("ValidTgts$ Creature | TgtZone$ Exile | WithCountersType$ P1P1 | WithCountersAmount$ 0 | "
                           "Origin$ Exile | Destination$ Battlefield"));
}

TEST(ZoneMovesWithCounters, PickedPermanentIsExiledWithACounter)
{
    EXPECT_TRUE(supported("Origin$ Battlefield | Destination$ Exile | Hidden$ True | ChangeType$ Creature.YouCtrl | "
                          "WithCountersType$ TAKEOVER"));
    EXPECT_TRUE(supported("Origin$ Battlefield | Destination$ Exile | Hidden$ True | ChangeType$ Creature.YouCtrl | "
                          "WithCountersType$ TAKEOVER | WithCountersAmount$ 2"));
}

TEST(ZoneMovesWithCounters, PickedPermanentWithCountersToAnotherZoneStaysManual)
{
    EXPECT_FALSE(supported("Origin$ Battlefield | Destination$ Hand | Hidden$ True | ChangeType$ Creature.YouCtrl | "
                           "WithCountersType$ TAKEOVER"));
    EXPECT_FALSE(supported("Origin$ Battlefield | Destination$ Exile | Hidden$ True | ChangeType$ Creature.YouCtrl | "
                           "WithCountersAmount$ 0 | WithCountersType$ TAKEOVER"));
}

TEST_F(T8629Test, ExiledCardReturnsWithCountersAndUndoRemovesThem)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::EXILE);
    Server_Card *spell = put(players[0], QStringLiteral("Test Back"), ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(arrowToCard(players[0], spell, bear), Response::RespOk);
    GameEventStorage asked;
    const Response::ResponseCode code = resolve(players[0], spell, asked);
    if (code != Response::RespOk) {
        for (const auto *item : asked.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                ADD_FAILURE() << item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason();
            }
        }
    }
    ASSERT_EQ(code, Response::RespOk) << "code " << int(code);
    answer(players[0], asked);
    Server_Card *back = find(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear"));
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(counterOn(back, QStringLiteral("P1P1")), 2);
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), nullptr);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);
    Server_Card *exiled = find(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear"));
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(counterOn(exiled, QStringLiteral("P1P1")), 0);
}

TEST_F(T8629Test, PickedPermanentIsExiledWithACounterAndUndoClearsIt)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Test Take"), ZoneNames::STACK);
    GameEventStorage asked;
    const Response::ResponseCode code = resolve(players[0], spell, asked);
    if (code != Response::RespOk) {
        for (const auto *item : asked.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                ADD_FAILURE() << item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason();
            }
        }
    }
    ASSERT_EQ(code, Response::RespOk) << "code " << int(code);
    answer(players[0], asked);
    EXPECT_EQ(find(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);
    Server_Card *exiled = find(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear"));
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(counterOn(exiled, QStringLiteral("TAKEOVER")), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_NE(find(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);
    EXPECT_EQ(find(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), nullptr);
}

namespace
{
QStringList reasonsOf(const char *script)
{
    QStringList out;
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);
    for (const auto &a : s.abilities) {
        out << a.reasons;
    }
    return out;
}
} // namespace

namespace
{
// The card's real script (forge-cards nine_lives_familiar.txt), verbatim.
const char *kNineLivesScript =
    "Name:Nine-Lives Familiar\nManaCost:1 B B\nTypes:Creature Cat\nPT:1/1\n"
    "K:etbCounter:REVIVAL:8:ValidCard$ Card.Self+wasCastByYou:This creature enters with eight revival counters on it "
    "if you cast it.\n"
    "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self+counters_GE1_REVIVAL | "
    "TriggerZones$ Battlefield | Execute$ TrigDelayTrigger | TriggerDescription$ When this creature dies, if it had a "
    "revival counter on it, return it to the battlefield with one fewer revival counter on it at the beginning of "
    "the next end step.\n"
    "SVar:TrigDelayTrigger:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player | Execute$ "
    "TrigReturn | RememberObjects$ TriggeredNewCardLKICopy | TriggerDescription$ Return this creature to the "
    "battlefield with one fewer revival counter on it at the beginning of the next end step.\n"
    "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | Destination$ "
    "Battlefield | GainControl$ True | WithCountersType$ REVIVAL | WithCountersAmount$ X\n"
    "SVar:X:Spawner>TriggeredCard$CardCounters.REVIVAL/Minus.1\n";
} // namespace

TEST(ZoneMovesWithCounters, HeartShapedHerbReturnsFromGraveyardOrExileWithCounters)
{
    EXPECT_TRUE(
        supported("Defined$ Remembered | Origin$ Graveyard,Exile | Destination$ Battlefield | GainControl$ True | "
                  "WithCountersType$ P1P1 | WithCountersAmount$ 3"));
    EXPECT_TRUE(supported("Defined$ Remembered | Origin$ Exile,Graveyard | Destination$ Battlefield | "
                          "WithCountersType$ P1P1 | WithCountersAmount$ 3"));
}

TEST(ZoneMovesWithCounters, RememberedReturnWithCountersReadsOnlyGraveyardAndExile)
{
    // Hand and battlefield origin lists, a zero amount and another destination stay manual.
    EXPECT_FALSE(supported("Defined$ Remembered | Origin$ Graveyard,Hand | Destination$ Battlefield | "
                           "WithCountersType$ P1P1 | WithCountersAmount$ 3"));
    EXPECT_FALSE(supported("Defined$ Remembered | Origin$ Battlefield,Graveyard | Destination$ Battlefield | "
                           "WithCountersType$ P1P1 | WithCountersAmount$ 3"));
    EXPECT_FALSE(supported("Defined$ Remembered | Origin$ Graveyard,Exile | Destination$ Battlefield | "
                           "WithCountersType$ P1P1 | WithCountersAmount$ 0"));
    EXPECT_FALSE(supported("Defined$ Remembered | Origin$ Graveyard,Exile | Destination$ Hand | "
                           "WithCountersType$ P1P1 | WithCountersAmount$ 3"));
}

TEST(ZoneMovesWithCounters, NineLivesFamiliarLinesAreSupported)
{
    const QStringList r = reasonsOf(kNineLivesScript);
    EXPECT_EQ(r.join(" ; ").toStdString(), std::string());
    // A plain `TriggeredCard$` amount in the delayed chain would read the delayed trigger's own event: refused.
    QString plain = QString::fromLatin1(kNineLivesScript);
    plain.replace(QStringLiteral("SVar:X:Spawner>"), QStringLiteral("SVar:X:"));
    EXPECT_FALSE(reasonsOf(plain.toLatin1().constData()).isEmpty());
}
