/** @file trigger_group_test.cpp
 *  @brief G1a: grouped trigger offers, one member per resolve: G1a: grouped trigger offers, one member per resolve
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_offer_lifecycle.h"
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
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    int memberLimit = 1000;
    int getTriggerOfferMemberLimit() const override
    {
        return memberLimit;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Made-up watchers: each offers a trigger when any creature enters. Different names are different scripts.
    {"watcher_a",
     "Name:Test Watcher A\nManaCost:1 G\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigLife | TriggerDescription$ Whenever a creature enters, gain 1 life.\n"
     "SVar:TrigLife:DB$ Draw | NumCards$ 1\n"},
    {"watcher_b",
     "Name:Test Watcher B\nManaCost:1 G\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigLife | TriggerDescription$ Whenever a creature enters, gain 2 life.\n"
     "SVar:TrigLife:DB$ Draw | NumCards$ 2\n"},
    // Puts a counter on itself, like Sazh's Chocobo.
    {"grower",
     "Name:Test Grower\nManaCost:G\nTypes:Creature Bird\nPT:0/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigGrow | TriggerDescription$ Put a +1/+1 counter on this creature.\n"
     "SVar:TrigGrow:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    // ActivationLimit$ 3 and ResolvedLimit$ 2 watchers.
    {"watcher_lim",
     "Name:Test Watcher Lim\nManaCost:1 G\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | ActivationLimit$ 3 | Execute$ TrigLife | TriggerDescription$ Limited.\n"
     "SVar:TrigLife:DB$ Draw | NumCards$ 1\n"},
    {"watcher_res",
     "Name:Test Watcher Res\nManaCost:1 G\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | ResolvedLimit$ 2 | Execute$ TrigLife | TriggerDescription$ Resolved limit.\n"
     "SVar:TrigLife:DB$ Draw | NumCards$ 1\n"},
    // Grants every creature its own enters trigger (AddTrigger$).
    {"banner",
     "Name:Test Banner\nManaCost:2\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ GT | AddSVar$ GA\n"
     "SVar:GT:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ GA | "
     "TriggerDescription$ When this enters, draw.\n"
     "SVar:GA:DB$ Draw | NumCards$ 1\n"},
};

const char *kMakerScripts[][2] = {
    // Makes a token when a nontoken creature enters.
    {"maker", "Name:Test Maker\nManaCost:1 G\nTypes:Enchantment\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl+nonToken | "
              "TriggerZones$ Battlefield | Execute$ TrigTok | TriggerDescription$ Make a pest.\n"
              "SVar:TrigTok:DB$ Token | TokenAmount$ 1 | TokenScript$ w_1_1_pest\n"},
    {"watcher_d", "Name:Test Watcher D\nManaCost:1 G\nTypes:Enchantment\n"
                  "T:Mode$ Drawn | ValidCard$ Card.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife | "
                  "TriggerDescription$ A card was drawn.\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Watcher A", "main");
    }
    deck.addCard("Test Watcher B", "main");
    deck.addCard("Test Watcher Lim", "main");
    deck.addCard("Test Watcher Lim", "main");
    deck.addCard("Test Watcher Res", "main");
    deck.addCard("Test Banner", "main");
    deck.addCard("Test Grower", "main");
    deck.addCard("Test Maker", "main");
    deck.addCard("Test Watcher D", "main");
    return deck.writeToString_Native().toStdString();
}

class TriggerGroupTest : public ::testing::Test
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
        for (const auto &[path, text] : kMakerScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("w_1_1_pest",
                                      "Name:Pest Token\nManaCost:no cost\nTypes:Creature Pest\nPT:1/1\nColors:white\n");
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

    static Response::ResponseCode
    resolveCount(Server_Player *player, Server_Card *card, quint32 count, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        cmd.set_count(count);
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

/// The offer tokens on @p player's stack, bottom to top.
static QList<Server_Card *> offers(Server_Player *player)
{
    QList<Server_Card *> out;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            out.append(card);
        }
    }
    return out;
}

static QList<Event_GameLogNotice> notices(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> out;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            out.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return out;
}

class TriggerGroupFixture : public TriggerGroupTest
{
protected:
    /// Moves the first @p count library cards (all Test Bears here) to @p player's battlefield in one command.
    Response::ResponseCode enterMany(Server_Player *player, int count, GameEventStorage &ges)
    {
        // Draw bears to hand by position, then move them to the table as a client would: offers are made in
        // processGameCommand, not in moveCard.
        const QList<Server_Card *> library = zone(player, ZoneNames::DECK)->getCards();
        QList<CardToMove> pulls;
        for (int i = 0; i < library.size() && pulls.size() < count; ++i) {
            if (library[i]->getName() == "Test Bear") {
                CardToMove pull;
                pull.set_card_id(i);
                pulls.append(pull);
            }
        }
        EXPECT_EQ(pulls.size(), count);
        QList<const CardToMove *> ptrs;
        for (const CardToMove &pull : pulls) {
            ptrs.append(&pull);
        }
        GameEventStorage drawGes;
        EXPECT_EQ(player->moveCard(drawGes, zone(player, ZoneNames::DECK), ptrs, zone(player, ZoneNames::HAND), 0, 0),
                  Response::RespOk);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        int moved = 0;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == "Test Bear" && moved < count) {
                cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
                ++moved;
            }
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }
};

TEST_F(TriggerGroupFixture, ThirtyEntersMakeOneToken)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage ges;
    ASSERT_EQ(enterMany(players[0], 30, ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getOfferCount(), 30);
    EXPECT_TRUE(tokens[0]->getAnnotation().endsWith(QStringLiteral(" x30")))
        << tokens[0]->getAnnotation().toStdString();
    const auto offered = notices(ges, Event_GameLogNotice::TRIGGER_OFFERED);
    ASSERT_EQ(offered.size(), 1);
    EXPECT_EQ(offered[0].value(), 30);
    EXPECT_TRUE(notices(ges, Event_GameLogNotice::TRIGGER_FLOOD_CAPPED).isEmpty());
    ServerInfo_Card info;
    tokens[0]->getInfo(&info);
    EXPECT_EQ(info.offer_count(), 30);
}

TEST_F(TriggerGroupFixture, EachResolveTakesOneMemberAndTheTokenStaysUntilTheLast)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 5, enterGes), Response::RespOk);
    Server_Card *token = offers(players[0]).value(0);
    ASSERT_NE(token, nullptr);
    const int tokenId = token->getId();
    QList<Server_Card *> seen;
    for (int n = 5; n >= 1; --n) {
        ASSERT_EQ(offers(players[0]).size(), 1) << n;
        token = offers(players[0]).first();
        EXPECT_EQ(token->getId(), tokenId);
        EXPECT_EQ(token->getOfferCount(), n);
        Server_Card *about = token->getOfferedEventCard();
        EXPECT_NE(about, nullptr);
        EXPECT_FALSE(seen.contains(about)) << "each member resolves against its own entering card";
        seen.append(about);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk);
    }
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(seen.size(), 5);
}

TEST_F(TriggerGroupFixture, TwoCopiesOfOneScriptShareAToken)
{
    startGame();
    put(players[0], "Test Watcher A");
    put(players[0], "Test Watcher A");
    GameEventStorage ges;
    ASSERT_EQ(enterMany(players[0], 3, ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getOfferCount(), 6) << "3 creatures x 2 watchers";
}

TEST_F(TriggerGroupFixture, DifferentScriptsDoNotShareAToken)
{
    startGame();
    put(players[0], "Test Watcher A");
    put(players[0], "Test Watcher B");
    GameEventStorage ges;
    ASSERT_EQ(enterMany(players[0], 3, ges), Response::RespOk);
    int total = 0;
    QSet<QString> names;
    for (Server_Card *token : offers(players[0])) {
        total += token->getOfferCount();
        names.insert(token->getName());
    }
    EXPECT_EQ(total, 6) << "no trigger is lost";
    EXPECT_EQ(names.size(), 2);
    EXPECT_EQ(offers(players[0]).size(), 2) << "A x3 and B x3, not six singles";
    for (Server_Card *token : offers(players[0])) {
        EXPECT_EQ(token->getOfferCount(), 3) << token->getName().toStdString();
    }
}

TEST_F(TriggerGroupFixture, MemberLimitOmitsTheRestAndSaysSo)
{
    server.memberLimit = 10;
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage ges;
    ASSERT_EQ(enterMany(players[0], 30, ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getOfferCount(), 10);
    const auto capped = notices(ges, Event_GameLogNotice::TRIGGER_FLOOD_CAPPED);
    ASSERT_EQ(capped.size(), 1);
    EXPECT_EQ(capped[0].value(), 20);
}

TEST_F(TriggerGroupFixture, UndoOfOneMemberPutsItBackInTheGroup)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 4, enterGes), Response::RespOk);
    Server_Card *token = offers(players[0]).first();
    const int tokenId = token->getId();
    Server_Card *first = token->getOfferedEventCard();
    GameEventStorage r1;
    ASSERT_EQ(resolve(players[0], token, r1), Response::RespOk);
    Server_Card *second = token->getOfferedEventCard();
    EXPECT_NE(first, second);
    GameEventStorage r2;
    ASSERT_EQ(resolve(players[0], token, r2), Response::RespOk);
    EXPECT_EQ(token->getOfferCount(), 2);

    GameEventStorage u1;
    ASSERT_EQ(undoResolve(players[0], u1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getId(), tokenId);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 3);
    EXPECT_EQ(offers(players[0]).first()->getOfferedEventCard(), second);
    GameEventStorage u2;
    ASSERT_EQ(undoResolve(players[0], u2), Response::RespOk);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 4);
    EXPECT_EQ(offers(players[0]).first()->getOfferedEventCard(), first);
    EXPECT_TRUE(offers(players[0]).first()->getAnnotation().endsWith(QStringLiteral(" x4")));
}

TEST_F(TriggerGroupFixture, UndoOfTheLastMemberMakesTheTokenAgain)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 2, enterGes), Response::RespOk);
    Server_Card *token = offers(players[0]).first();
    GameEventStorage r1;
    ASSERT_EQ(resolve(players[0], token, r1), Response::RespOk);
    Server_Card *last = token->getOfferedEventCard();
    GameEventStorage r2;
    ASSERT_EQ(resolve(players[0], token, r2), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    GameEventStorage u;
    ASSERT_EQ(undoResolve(players[0], u), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedEventCard(), last);
}

TEST_F(TriggerGroupFixture, DecliningTheTokenDeclinesTheWholeGroup)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 6, enterGes), Response::RespOk);
    Server_Card *token = offers(players[0]).first();
    CardToMove move;
    move.set_card_id(token->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerGroupFixture, ActivationLimitGroupsMembersOfOneWatcherUpToTheLimit)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher Lim");
    ASSERT_NE(watcher, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(enterMany(players[0], 10, ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1) << "ten limited offers share one token";
    EXPECT_EQ(tokens[0]->getOfferCount(), 3) << "ActivationLimit$ 3 counts each member";
    EXPECT_EQ(watcher->getActivationCount(rules::TriggerSpec::activationKey(0), game->getTurnEpoch()), 3);
}

TEST_F(TriggerGroupFixture, ActivationLimitGroupsStayPerWatcher)
{
    startGame();
    Server_Card *a = put(players[0], "Test Watcher Lim");
    Server_Card *b = put(players[0], "Test Watcher Lim");
    GameEventStorage ges;
    ASSERT_EQ(enterMany(players[0], 2, ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    int total = 0;
    for (Server_Card *token : tokens) {
        total += token->getOfferCount();
    }
    EXPECT_EQ(total, 4) << "each watcher counts its own two uses";
    EXPECT_GE(tokens.size(), 2) << "a token never mixes two watcher permanents";
    for (Server_Card *token : tokens) {
        QSet<Server_Card *> sources{token->getOfferedTriggerSource()};
        for (const OfferedMember &member : token->getOfferedQueue()) {
            sources.insert(qobject_cast<Server_Card *>(member.source.data()));
        }
        EXPECT_EQ(sources.size(), 1);
    }
    EXPECT_EQ(a->getActivationCount(rules::TriggerSpec::activationKey(0), game->getTurnEpoch()), 2);
    EXPECT_EQ(b->getActivationCount(rules::TriggerSpec::activationKey(0), game->getTurnEpoch()), 2);
}

TEST_F(TriggerGroupFixture, WithdrawingAGroupGivesEveryUseBack)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher Lim");
    GameEventStorage ges;
    ASSERT_EQ(enterMany(players[0], 3, ges), Response::RespOk);
    Server_Card *token = offers(players[0]).value(0);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(token->getOfferCount(), 3);
    const int key = rules::TriggerSpec::activationKey(0);
    EXPECT_EQ(watcher->getActivationCount(key, game->getTurnEpoch()), 3);
    GameEventStorage withdraw;
    effectsupport::withdrawOffers(game, {{players[0]->getPlayerId(), token->getId()}}, withdraw);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(watcher->getActivationCount(key, game->getTurnEpoch()), 0);
}

TEST_F(TriggerGroupFixture, ResolvedLimitGroupsAndTheResolverStopsAtTheLimit)
{
    startGame();
    put(players[0], "Test Watcher Res");
    GameEventStorage ges;
    ASSERT_EQ(enterMany(players[0], 5, ges), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *token = offers(players[0]).first();
    EXPECT_EQ(token->getOfferCount(), 5);
    const int tokenId = token->getId();
    int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    for (int n = 0; n < 5 && !offers(players[0]).isEmpty(); ++n) {
        GameEventStorage r;
        resolve(players[0], offers(players[0]).first(), r);
        EXPECT_TRUE(offers(players[0]).isEmpty() || offers(players[0]).first()->getId() == tokenId);
    }
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size() - handBefore, 2)
        << "only two of the five members ran";
}

TEST_F(TriggerGroupFixture, GrantedTriggersShareATokenByGrantingCard)
{
    startGame();
    put(players[0], "Test Banner");
    GameEventStorage ges;
    ASSERT_EQ(enterMany(players[0], 6, ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1) << "six granted offers of one granting card share a token";
    EXPECT_EQ(tokens[0]->getName(), "Test Banner");
    EXPECT_EQ(tokens[0]->getOfferCount(), 6);
    QSet<Server_Card *> sources;
    for (int n = 6; n >= 1; --n) {
        Server_Card *token = offers(players[0]).value(0);
        ASSERT_NE(token, nullptr);
        EXPECT_EQ(token->getOfferCount(), n);
        sources.insert(token->getOfferedTriggerSource());
        GameEventStorage r;
        ASSERT_EQ(resolve(players[0], token, r), Response::RespOk);
    }
    EXPECT_EQ(sources.size(), 6) << "each member keeps its own granted permanent";
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerGroupFixture, ResolveAllTakesEveryMemberInOneCommand)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 5, enterGes), Response::RespOk);
    Server_Card *token = offers(players[0]).first();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolveCount(players[0], token, 0, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size() - handBefore, 5);
    EXPECT_EQ(notices(ges, Event_GameLogNotice::CARD_RESOLVED).size(), 5);
    EXPECT_TRUE(notices(ges, Event_GameLogNotice::OFFER_GROUP_STOPPED).isEmpty());
}

TEST_F(TriggerGroupFixture, ResolveNLeavesTheRestGrouped)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 5, enterGes), Response::RespOk);
    Server_Card *token = offers(players[0]).first();
    const int tokenId = token->getId();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolveCount(players[0], token, 3, ges), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getId(), tokenId);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size() - handBefore, 3);
    EXPECT_TRUE(notices(ges, Event_GameLogNotice::OFFER_GROUP_STOPPED).isEmpty()) << "N was reached, not stopped";
}

TEST_F(TriggerGroupFixture, CountBeyondTheGroupResolvesWhatThereIs)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 3, enterGes), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCount(players[0], offers(players[0]).first(), 10, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(notices(ges, Event_GameLogNotice::OFFER_GROUP_STOPPED).isEmpty());
}

TEST_F(TriggerGroupFixture, CountOfOneOrAbsentResolvesOne)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 4, enterGes), Response::RespOk);
    GameEventStorage g1;
    ASSERT_EQ(resolveCount(players[0], offers(players[0]).first(), 1, g1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 3);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), g2), Response::RespOk);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 2);
}

TEST_F(TriggerGroupFixture, ResolveAllUndoesAsOneUnitAndRebuildsTheGroup)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 4, enterGes), Response::RespOk);
    Server_Card *token = offers(players[0]).first();
    Server_Card *firstMember = token->getOfferedEventCard();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolveCount(players[0], token, 0, ges), Response::RespOk);
    ASSERT_TRUE(offers(players[0]).isEmpty());
    GameEventStorage u;
    ASSERT_EQ(undoResolve(players[0], u), Response::RespOk);
    EXPECT_EQ(notices(u, Event_GameLogNotice::RESOLVE_UNDONE).size(), 1);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 4);
    EXPECT_EQ(offers(players[0]).first()->getOfferedEventCard(), firstMember);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    // The whole command was one record: next is the play that set the triggers off.
    const int table = zone(players[0], ZoneNames::TABLE)->getCards().size();
    GameEventStorage again;
    ASSERT_EQ(undoResolve(players[0], again), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), table - 4);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerGroupFixture, ResolveNUndoesAsOneUnit)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 5, enterGes), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCount(players[0], offers(players[0]).first(), 3, ges), Response::RespOk);
    ASSERT_EQ(offers(players[0]).first()->getOfferCount(), 2);
    GameEventStorage u;
    ASSERT_EQ(undoResolve(players[0], u), Response::RespOk);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 5);
}

TEST_F(TriggerGroupFixture, ResolveAllStopsAtTheResolvedLimitWhichRemovesTheToken)
{
    startGame();
    put(players[0], "Test Watcher Res");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 5, enterGes), Response::RespOk);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolveCount(players[0], offers(players[0]).first(), 0, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size() - handBefore, 2);
}

TEST_F(TriggerGroupFixture, ResolveAllStopsWhenAMemberPutsANewOfferOnAStack)
{
    startGame();
    put(players[0], "Test Watcher A");
    put(players[0], "Test Watcher D");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 4, enterGes), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        if (offer->getName() == "Test Watcher A") {
            token = offer;
        }
    }
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(token->getOfferCount(), 4);
    const int tokenId = token->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolveCount(players[0], token, 0, ges), Response::RespOk);
    const auto stopped = notices(ges, Event_GameLogNotice::OFFER_GROUP_STOPPED);
    ASSERT_EQ(stopped.size(), 1);
    EXPECT_EQ(stopped[0].value(), 1);
    EXPECT_EQ(stopped[0].remaining(), 3);
    EXPECT_EQ(stopped[0].card_id(), tokenId);
    EXPECT_FALSE(QString::fromStdString(stopped[0].reason()).isEmpty());
    Server_Card *left = zone(players[0], ZoneNames::STACK)->getCard(tokenId);
    ASSERT_NE(left, nullptr);
    EXPECT_EQ(left->getOfferCount(), 3) << "the rest stays grouped";
    bool drawOffer = false;
    for (Server_Card *offer : offers(players[0])) {
        drawOffer = drawOffer || offer->getName() == "Test Watcher D";
    }
    EXPECT_TRUE(drawOffer);
    GameEventStorage u;
    ASSERT_EQ(undoResolve(players[0], u), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCard(tokenId)->getOfferCount(), 4);
    for (Server_Card *offer : offers(players[0])) {
        EXPECT_NE(offer->getName(), "Test Watcher D") << "undo withdraws the offer the member made";
    }
}

TEST_F(TriggerGroupFixture, ResolveAllStopsWhenAMemberPutsCardsOntoTheBattlefield)
{
    startGame();
    put(players[0], "Test Maker");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 4, enterGes), Response::RespOk);
    Server_Card *token = offers(players[0]).first();
    ASSERT_EQ(token->getOfferCount(), 4);
    const int tokenId = token->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolveCount(players[0], token, 0, ges), Response::RespOk);
    const auto stopped = notices(ges, Event_GameLogNotice::OFFER_GROUP_STOPPED);
    ASSERT_EQ(stopped.size(), 1);
    EXPECT_EQ(stopped[0].value(), 1);
    EXPECT_EQ(stopped[0].remaining(), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCard(tokenId)->getOfferCount(), 3);
}

TEST_F(TriggerGroupFixture, ACountOtherThanOneOnANonOfferIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolveCount(players[0], bear, 0, ges), Response::RespOk);
    EXPECT_EQ(notices(ges, Event_GameLogNotice::RESOLVE_REFUSED).size(), 1);
    EXPECT_NE(zone(players[0], ZoneNames::STACK)->getCard(bear->getId()), nullptr) << "nothing changed";
}

/// #1761: a Resolve sent again after the first one finished names a stack entry that is gone. It is refused and
/// touches nothing else, whichever of the two entries was resolved.
TEST_F(TriggerGroupFixture, ARepeatedResolveOfASingleTriggerIsRefusedAndLeavesTheNextEntry)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *grower = put(p, "Test Grower");
    ASSERT_NE(grower, nullptr);
    ASSERT_NE(put(p, "Test Watcher A"), nullptr);

    const auto counters = [grower]() { return grower->getCounter(grower->counterIdForType(QStringLiteral("P1P1"))); };
    const auto handSize = [p]() { return zone(p, ZoneNames::HAND)->getCards().size(); };
    // Sent the way a client's command arrives, so everything that runs after a command runs here too.
    const auto sendResolve = [p](int cardId) {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(cardId);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return p->processGameCommand(command, rc, ges);
    };

    for (const bool growerFirst : {true, false}) {
        SCOPED_TRACE(growerFirst ? "the counter trigger first" : "the draw trigger first");
        GameEventStorage enterGes;
        ASSERT_EQ(enterMany(p, 1, enterGes), Response::RespOk);
        const int hand = handSize();
        const int table = zone(p, ZoneNames::TABLE)->getCards().size();
        const QList<Server_Card *> both = offers(p);
        ASSERT_EQ(both.size(), 2);
        ASSERT_EQ(both[0]->getOfferCount(), 1);
        ASSERT_EQ(both[1]->getOfferCount(), 1);
        const bool growerIsFirst = both[0]->getName() == QStringLiteral("Test Grower");
        ASSERT_NE(growerIsFirst, both[1]->getName() == QStringLiteral("Test Grower"));
        const int resolvedId = both[growerIsFirst == growerFirst ? 0 : 1]->getId();
        const int otherId = both[growerIsFirst == growerFirst ? 1 : 0]->getId();
        const int wantCounters = growerFirst ? 1 : 0;
        const int wantHand = growerFirst ? hand : hand + 1;

        ASSERT_EQ(sendResolve(resolvedId), Response::RespOk);
        EXPECT_EQ(counters(), wantCounters);
        EXPECT_EQ(handSize(), wantHand);

        EXPECT_EQ(sendResolve(resolvedId), Response::RespNameNotFound);
        EXPECT_EQ(counters(), wantCounters) << "the trigger happened once";
        EXPECT_EQ(handSize(), wantHand) << "the other entry was not resolved in its place";
        ASSERT_EQ(offers(p).size(), 1);
        EXPECT_EQ(offers(p).first()->getId(), otherId);

        GameEventStorage undoGes;
        ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
        EXPECT_EQ(counters(), 0) << "one undo takes it all back";
        EXPECT_EQ(handSize(), hand);
        EXPECT_EQ(offers(p).size(), 2);
        // The refused request left no entry of its own: next is the play that set both triggers off. One of the two
        // offers is a new object since the undo above, and goes with that play all the same.
        GameEventStorage playGes;
        ASSERT_EQ(undoResolve(p, playGes), Response::RespOk) << noticeText(playGes).toStdString();
        EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), table - 1);
        EXPECT_EQ(handSize(), hand + 1);
        EXPECT_TRUE(offers(p).isEmpty());
    }
}

} // namespace
