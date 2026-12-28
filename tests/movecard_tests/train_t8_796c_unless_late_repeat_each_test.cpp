/** @file train_t8_796c_unless_late_repeat_each_test.cpp
 *  @brief t8-796c: a late unless inside RepeatEach pass bodies (join forces)
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Returns the lowest number unless the test queued draws: then each call takes the next one, so a number drawn
/// twice by mistake is visible as a different value.
class QuietRng : public RNG_Abstract
{
public:
    QList<unsigned int> queued;
    unsigned int rand(int min, int) override
    {
        return queued.isEmpty() ? static_cast<unsigned int>(min) : queued.takeFirst();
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
    // Minds Aglow's shape: each player picks a number and pays that much mana for it, the payments add up in an
    // SVar, and then each player draws the total.
    {"join", "Name:Test Join\nManaCost:U\nTypes:Sorcery\n"
             "A:SP$ RepeatEach | RepeatPlayers$ Player | StartingWith$ You | RepeatSubAbility$ DBPay | "
             "SubAbility$ DBDraw\n"
             "SVar:DBPay:DB$ ChooseNumber | Defined$ Player.IsRemembered | Min$ 0 | Max$ 3 | SubAbility$ DBStore\n"
             "SVar:DBStore:DB$ StoreSVar | SVar$ JoinForcesAmount | Type$ CountSVar | "
             "Expression$ JoinForcesAmount/Plus.Y | UnlessCost$ Y | UnlessPayer$ Player.IsRemembered | "
             "UnlessSwitched$ True\n"
             "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ JoinForcesAmount | SubAbility$ DBReset\n"
             "SVar:DBReset:DB$ StoreSVar | SVar$ JoinForcesAmount | Type$ Number | Expression$ 0\n"
             "SVar:Y:Count$ChosenNumber\nSVar:JoinForcesAmount:Number$0\n"},
    // Liege of the Hollows' shape: the unless sits on the effect link of the pass itself.
    {"squirrels", "Name:Test Squirrels\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ RepeatEach | RepeatPlayers$ Player | StartingWith$ You | RepeatSubAbility$ DBPay\n"
                  "SVar:DBPay:DB$ ChooseNumber | Defined$ Player.IsRemembered | Min$ 0 | Max$ 3 | "
                  "SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ Player.IsRemembered | NumCards$ Y | UnlessCost$ Y | "
                  "UnlessPayer$ Player.IsRemembered | UnlessSwitched$ True\n"
                  "SVar:Y:Count$ChosenNumber\n"},
};

const char *kPickedByAnother =
    "Name:Test Other\nManaCost:U\nTypes:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Player | StartingWith$ You | RepeatSubAbility$ DBPay\n"
    "SVar:DBPay:DB$ ChooseNumber | Defined$ You | Max$ 3 | SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | NumCards$ Y | UnlessCost$ Y | UnlessPayer$ Player.IsRemembered | UnlessSwitched$ True\n"
    "SVar:Y:Count$ChosenNumber\n";

const char *kNoPick =
    "Name:Test NoPick\nManaCost:U\nTypes:Sorcery\n"
    "A:SP$ RepeatEach | RepeatPlayers$ Player | StartingWith$ You | RepeatSubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | NumCards$ Y | UnlessCost$ Y | UnlessPayer$ Player.IsRemembered | UnlessSwitched$ True\n"
    "SVar:Y:Count$ChosenNumber\n";

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Join", "Test Squirrels"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    QStringList all;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        all += support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

class T8796cGame : public ::testing::Test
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(unsigned option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_option(option);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    /// Puts @p count bears in the first player's hand (the opening hand isn't drawn here).
    void fillHand(int count)
    {
        for (int i = 0; i < count; ++i) {
            const QList<Server_Card *> cards = zone(players[0], ZoneNames::DECK)->getCards();
            int index = 0;
            while (index < cards.size() && cards[index]->getName() != QLatin1String("Test Bear")) {
                ++index;
            }
            ASSERT_LT(index, cards.size());
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&move},
                                           zone(players[0], ZoneNames::HAND), 0, 0),
                      Response::RespOk);
        }
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

int handSize(Server_Player *p)
{
    return p->getZones().value(ZoneNames::HAND)->getCards().size();
}

const QString kReason = QStringLiteral("unless:cost:ChosenNumber");

TEST(T8796cParser, APassBodyPaidByItsOwnPickerIsNoLongerRefused)
{
    EXPECT_TRUE(reasonsOf(kScripts[1][1]).isEmpty()) << reasonsOf(kScripts[1][1]).join(" ; ").toStdString();
    EXPECT_TRUE(reasonsOf(kScripts[2][1]).isEmpty()) << reasonsOf(kScripts[2][1]).join(" ; ").toStdString();
}

TEST(T8796cParser, APayerWhoDidNotPickOrANumberNobodyPickedStaysManual)
{
    EXPECT_TRUE(reasonsOf(kPickedByAnother).contains(kReason));
    EXPECT_TRUE(reasonsOf(kNoPick).contains(kReason));
}

Server_Player *playerById(Server_Player *const *all, int id)
{
    for (int i = 0; i < 3; ++i) {
        if (all[i]->getPlayerId() == id) {
            return all[i];
        }
    }
    return nullptr;
}

/// The responder of the open question answers it (each pass asks its own player).
#define ANSWER(opt)                                                                                                    \
    do {                                                                                                               \
        ASSERT_NE(game->getPendingResolve(), nullptr);                                                                 \
        Server_Player *who = playerById(players, game->getPendingResolve()->spec.responderId);                         \
        Command_PromptResponse cmd;                                                                                    \
        cmd.set_prompt_id(pendingId());                                                                                \
        cmd.add_option(opt);                                                                                           \
        ResponseContainer rc(0);                                                                                       \
        GameEventStorage answered;                                                                                     \
        ASSERT_EQ(who->cmdPromptResponse(cmd, rc, answered), Response::RespOk) << noticeText(answered).toStdString();  \
    } while (false)

void giveMana(Server_Player *p, int amount)
{
    const int colorless = ManaTapper::counterIdFor(p, QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    ASSERT_TRUE(p->getCounters().value(colorless)->setCount(amount));
}

int manaOf(Server_Player *p)
{
    return p->getCounters().value(ManaTapper::counterIdFor(p, QLatin1Char('C')))->getCount();
}

TEST_F(T8796cGame, EachPassAsksItsPlayerForTheNumberThenThePaymentAndTheTotalIsDrawn)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Join", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    giveMana(players[0], 3);
    giveMana(players[1], 3);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    // The caster picks 2 and pays.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.responderId, players[0]->getPlayerId());
    ANSWER(2);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ANSWER(0);
    // The next player picks 1 and pays.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ANSWER(1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    ANSWER(0);
    // The third player can pay nothing: asked for a number, never for the payment.
    while (game->getPendingResolve()) {
        ANSWER(1);
    }
    EXPECT_EQ(handSize(players[0]), hand + 3) << "2 + 1 mana paid, 0 + the unpayable one not counted";
    EXPECT_EQ(manaOf(players[0]), 1);
    EXPECT_EQ(manaOf(players[1]), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(manaOf(players[0]), 3);
    EXPECT_EQ(manaOf(players[1]), 3);
}

TEST_F(T8796cGame, DecliningEveryPaymentDrawsNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Join", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    giveMana(players[0], 3);
    giveMana(players[1], 3);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 12) {
        const bool pay = game->getPendingResolve()->spec.kind == PromptSpec::UnlessPay;
        ANSWER(pay ? 1 : 2);
    }
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(manaOf(players[0]), 3);
    EXPECT_EQ(manaOf(players[1]), 3);
}

TEST_F(T8796cGame, ThePassPlayerPaysForTheEffectOnTheLinkItself)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Squirrels", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    giveMana(players[1], 3);
    const int handOne = handSize(players[1]);
    const int handZero = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 12) {
        const auto &spec = game->getPendingResolve()->spec;
        const bool second = spec.responderId == players[1]->getPlayerId();
        const bool pay = spec.kind == PromptSpec::UnlessPay;
        ANSWER(pay ? 0 : (second ? 2 : 0));
    }
    EXPECT_EQ(handSize(players[1]), handOne + 2);
    EXPECT_EQ(manaOf(players[1]), 1);
    EXPECT_EQ(handSize(players[0]), handZero);
}

} // namespace
