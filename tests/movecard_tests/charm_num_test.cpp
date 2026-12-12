/** @file charm_num_test.cpp
 *  @brief CHARM-NUM: CharmNum$ / MinCharmNum$ as SVars and expressions, multi-select PICK_MODE, modes with no legal target, undo. Real Forge scripts need FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"twin", "Name:Test Twin\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Charm | Choices$ DBDraw,DBGain | CharmNum$ 2\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 4 | SpellDescription$ Gain 4 life.\n"},
    {"deadend", "Name:Test Dead End\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ Charm | Choices$ DBKill,DBSmite\n"
                "SVar:DBKill:DB$ Destroy | ValidTgts$ Creature | SpellDescription$ Destroy target creature.\n"
                "SVar:DBSmite:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | SpellDescription$ Two damage to target creature.\n"},
    {"upto", "Name:Test Upto\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Charm | MinCharmNum$ 0 | CharmNum$ X | Choices$ DBDraw,DBGain\n"
             "SVar:X:Count$Valid Creature.YouCtrl\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 4 | SpellDescription$ Gain 4 life.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"noopcharm", "Name:Test NoOp Charm\nManaCost:U\nTypes:Instant\n"
                  "A:SP$ Charm | Choices$ DBNothing,DBDraw | CharmNum$ 1\n"
                  "SVar:DBNothing:DB$ Nothing | SpellDescription$ Do nothing.\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
    {"noopbranch", "Name:Test NoOp Branch\nManaCost:1 G\nTypes:Sorcery\n"
                   "A:SP$ Nothing | SubAbility$ DBCheck\n"
                   "SVar:DBCheck:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
                   "TrueSubAbility$ DBGain | FalseSubAbility$ DBLose\n"
                   "SVar:X:Count$Valid Creature.YouCtrl\n"
                   "SVar:DBGain:DB$ GainLife | LifeAmount$ 3\n"
                   "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Twin", "Test Dead End", "Test Upto", "Akroma's Will", "Inscription of Abundance"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test NoOp Charm", "main");
    deck.addCard("Test NoOp Branch", "main");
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

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class CharmNumTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const char *file : {"a/akromas_will.txt", "i/inscription_of_abundance.txt"}) {
            QFile f(QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER") + "/" + file);
            if (f.open(QIODevice::ReadOnly)) {
                server.library.addScript(file, QString::fromUtf8(f.readAll()));
            }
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
        return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
    }

    /// Activates ability @p index of @p card; the ability token is the new top of the caster's stack.
    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode answerAmounts(Server_Player *player,
                                                unsigned promptId,
                                                std::initializer_list<int> amounts,
                                                GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int amount : amounts) {
            cmd.add_amount(amount);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};




} // namespace

#define NEED_FORGE()                                                                                                   \
    if (QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER").isEmpty()) {                                                                   \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(CharmNumTest, SupportCheckAcceptsComputedCharmCounts)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{{"X", "Count$Kicked.0.1"}, {"DBA", "DB$ GainLife | LifeAmount$ 1"}};
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Charm | MinCharmNum$ X | CharmNum$ 3 | Choices$ DBA"), false, &svars), QStringList{});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ Charm | CharmNum$ Count$Bogus | Choices$ DBA"), false, &svars)
                    .contains("count:Bogus"));
}

TEST_F(CharmNumTest, UpToCountComesFromTheBoardAndAllowsNone)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Upto", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    EXPECT_EQ(ask.prompt().min(), 0u);
    EXPECT_EQ(ask.prompt().max(), 1u); // one creature: up to one mode
    GameEventStorage ges2;
    EXPECT_NE(answer(players[0], ask.prompt().prompt_id(), {0, 1}, ges2), Response::RespOk); // two is over the cap
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges3;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {}, ges3), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(CharmNumTest, MultiModeRunsEveryChosenModeAndUndoRestoresIt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Twin", ZoneNames::STACK);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    EXPECT_EQ(ask.prompt().min(), 2u);
    EXPECT_EQ(ask.prompt().max(), 2u);
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1, 0}, ges2), Response::RespOk); // any order: printed order runs
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(CharmNumTest, SpellWithNoLegalModeIsRefused)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dead End", ZoneNames::STACK); // no creature anywhere
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains("no legal choice of modes")) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(CharmNumTest, RealChooseOneUnlessCommanderLetsBothThroughAndUndoes)
{
    NEED_FORGE();
    startGame();
    Server_Card *spell = put(players[0], "Akroma's Will", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    EXPECT_EQ(ask.prompt().min(), 1u);
    EXPECT_EQ(ask.prompt().max(), 1u); // no commander on the battlefield
    GameEventStorage cancel;
    EXPECT_NE(answer(players[0], ask.prompt().prompt_id(), {0, 1}, cancel), Response::RespOk);

    // With a commander on the battlefield the same spell may take both modes.
    Server_Card *commander = put(players[0], "Test Bear", ZoneNames::TABLE);
    commander->setCommander(true);
    Server_Card *again = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], again, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ask = requestOf(ges2);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    EXPECT_EQ(ask.prompt().min(), 1u);
    EXPECT_EQ(ask.prompt().max(), 2u);
    GameEventStorage ges3;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0, 1}, ges3), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(CharmNumTest, RealKickerEscalationOffersAnyNumberWhenKicked)
{
    NEED_FORGE();
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    Server_Card *foe = put(players[1], "Test Bear", ZoneNames::TABLE);
    foe->setPT("2/2");
    Server_Card *spell = put(players[0], "Inscription of Abundance", ZoneNames::STACK);

    // A manual cast doesn't know whether it was kicked: the count of modes can't be worked out.
    GameEventStorage manual;
    EXPECT_NE(resolve(players[0], spell, manual), Response::RespOk);
    EXPECT_TRUE(refusalOf(manual).contains("CharmNum")) << refusalOf(manual).toStdString();

    spell->setKickerPaid(1, false);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    EXPECT_EQ(ask.prompt().min(), 0u); // kicked: any number
    EXPECT_EQ(ask.prompt().max(), 3u);
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(countOf(bear, "P1P1"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
}

TEST_F(CharmNumTest, ChoosingNothingModeResolvesToNoOpAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test NoOp Charm", ZoneNames::STACK);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    EXPECT_EQ(ask.prompt().options_size(), 2);

    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(CharmNumTest, NothingBeforeBranchExecutesAndUndoes)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test NoOp Branch", ZoneNames::STACK);
    const int lifeBefore = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), lifeBefore + 3);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), lifeBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}
