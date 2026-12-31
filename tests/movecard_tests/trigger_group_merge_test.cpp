/** @file trigger_group_merge_test.cpp
 *  @brief #1748: merging repeated trigger offers already on the stack into one group (Command_ResolveCard.merge),
 *         and undo through a merge. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_support_offer_lifecycle.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
    // #2018: a watcher whose trigger asks its controller a question, and a permanent with an activated ability.
    {"watcher_c",
     "Name:Test Watcher C\nManaCost:1 G\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigChoose | TriggerDescription$ Whenever a creature enters, choose.\n"
     "SVar:TrigChoose:DB$ GenericChoice | Defined$ You | Choices$ DBOne,DBTwo\n"
     "SVar:DBOne:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw one.\n"
     "SVar:DBTwo:DB$ Draw | NumCards$ 2 | SpellDescription$ Draw two.\n"},
    // OPTIONAL-DECIDER-MERGE: an opponent's creature entering offers that player (the decider) the choice; the
    // ability is still controlled by this enchantment's controller.
    {"watcher_e", "Name:Test Watcher E\nManaCost:1 G\nTypes:Enchantment\n"
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | "
                  "TriggerZones$ Battlefield | OptionalDecider$ TriggeredPlayer | Execute$ TrigLife | "
                  "TriggerDescription$ Whenever an opponent's creature enters, its controller may gain 1 life.\n"
                  "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"pinger", "Name:Test Pinger\nManaCost:1\nTypes:Artifact\n"
               "A:AB$ Draw | Cost$ T | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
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
    deck.addCard("Test Maker", "main");
    deck.addCard("Test Watcher D", "main");
    deck.addCard("Test Watcher C", "main");
    deck.addCard("Test Watcher E", "main");
    deck.addCard("Test Pinger", "main");
    return deck.writeToString_Native().toStdString();
}

class TriggerMergeTest : public ::testing::Test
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

class TriggerMergeFixture : public TriggerMergeTest
{
protected:
    /// Moves the first @p count library cards (all Test Bears here) to @p player's battlefield in one command.
    /// Separate commands, one creature each: single offers for each watcher, none grouped.
    void enterSeparately(Server_Player *player, int commands)
    {
        for (int i = 0; i < commands; ++i) {
            GameEventStorage ges;
            ASSERT_EQ(enterMany(player, 1, ges), Response::RespOk);
        }
    }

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

namespace
{
Response::ResponseCode merge(Server_Player *player, Server_Card *card, GameEventStorage &ges)
{
    Command_ResolveCard cmd;
    cmd.set_card_id(card->getId());
    cmd.set_merge(true);
    ResponseContainer rc(0);
    return player->cmdResolveCard(cmd, rc, ges);
}
} // namespace

TEST_F(TriggerMergeFixture, SeparateOffersStayApartUntilTheyAreMerged)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 3);
    ASSERT_EQ(offers(players[0]).size(), 3) << "nothing merges by itself";
}

TEST_F(TriggerMergeFixture, MergeTakesTheOtherOffersIntoOneGroupInStackOrder)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 3);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 3);
    GameEventStorage ges;
    ASSERT_EQ(merge(players[0], tokens[0], ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *group = offers(players[0]).first();
    EXPECT_EQ(group->getOfferCount(), 3);
    EXPECT_TRUE(group->getAnnotation().endsWith(QStringLiteral(" x3")));
    EXPECT_EQ(group->getOfferedQueue().size(), 2);
    EXPECT_EQ(group->getOfferedQueue()[0].originId, tokens[1]->getId());
    EXPECT_EQ(group->getOfferedQueue()[1].originId, tokens[2]->getId());
    const auto merged = notices(ges, Event_GameLogNotice::OFFERS_MERGED);
    ASSERT_EQ(merged.size(), 1);
    EXPECT_EQ(merged[0].value(), 2);
    EXPECT_EQ(merged[0].remaining(), 3);
}

TEST_F(TriggerMergeFixture, ADifferentScriptDoesNotMerge)
{
    startGame();
    put(players[0], "Test Watcher A");
    put(players[0], "Test Watcher B");
    enterSeparately(players[0], 2);
    ASSERT_EQ(offers(players[0]).size(), 4) << "A, B, A, B";
    Server_Card *firstA = nullptr;
    for (Server_Card *token : offers(players[0])) {
        if (token->getName() == "Test Watcher A") {
            firstA = token;
            break;
        }
    }
    ASSERT_NE(firstA, nullptr);
    // #2018: a merge joins only a contiguous run of its own group; the B offer between the two A offers stops it.
    GameEventStorage ges;
    EXPECT_EQ(merge(players[0], firstA, ges), Response::RespContextError);
    EXPECT_EQ(offers(players[0]).size(), 4) << "A, B, A, B: every offer keeps its place";
    for (Server_Card *token : offers(players[0])) {
        EXPECT_EQ(token->getOfferCount(), 1);
    }
}

TEST_F(TriggerMergeFixture, MergeNeverCrossesPlayers)
{
    startGame();
    put(players[0], "Test Watcher A");
    put(players[1], "Test Watcher A");
    enterSeparately(players[0], 2);
    enterSeparately(players[1], 2);
    ASSERT_EQ(offers(players[0]).size(), 2);
    ASSERT_EQ(offers(players[1]).size(), 2);
    GameEventStorage ges;
    ASSERT_EQ(merge(players[0], offers(players[0]).first(), ges), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[1]).size(), 2);
}

TEST_F(TriggerMergeFixture, NothingToMergeIsRefusedAndChangesNothing)
{
    startGame();
    put(players[0], "Test Watcher A");
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 1, enterGes), Response::RespOk);
    GameEventStorage ges;
    const int gapsBefore = game->gapRecorder().total();
    EXPECT_EQ(merge(players[0], offers(players[0]).first(), ges), Response::RespContextError);
    EXPECT_GT(game->gapRecorder().total(), gapsBefore) << "a refused merge is on record";
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_FALSE(noticeText(ges).isEmpty());
}

TEST_F(TriggerMergeFixture, MergeOnANonOfferIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    const int gapsBefore = game->gapRecorder().total();
    EXPECT_EQ(merge(players[0], bear, ges), Response::RespContextError);
    EXPECT_GT(game->gapRecorder().total(), gapsBefore) << "a refused merge is on record";
}

TEST_F(TriggerMergeFixture, MemberLimitKeepsTheRestApart)
{
    server.memberLimit = 2;
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 3);
    ASSERT_EQ(offers(players[0]).size(), 3);
    GameEventStorage ges;
    ASSERT_EQ(merge(players[0], offers(players[0]).first(), ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 2);
    EXPECT_EQ(tokens[0]->getOfferCount() + tokens[1]->getOfferCount(), 3);
    EXPECT_LE(tokens[0]->getOfferCount(), 2);
}

TEST_F(TriggerMergeFixture, LimitedOffersMergeOnlyWithTheSameWatcher)
{
    startGame();
    put(players[0], "Test Watcher Lim");
    enterSeparately(players[0], 2); // the first watcher's two offers, side by side
    put(players[0], "Test Watcher Lim");
    enterSeparately(players[0], 1); // one more from each watcher, in either order
    ASSERT_EQ(offers(players[0]).size(), 4);
    GameEventStorage ges;
    ASSERT_EQ(merge(players[0], offers(players[0]).first(), ges), Response::RespOk);
    const int left = int(offers(players[0]).size());
    EXPECT_TRUE(left == 2 || left == 3) << "the first watcher's run merged and stopped at the second watcher's offer";
    for (Server_Card *token : offers(players[0])) {
        QSet<Server_Card *> sources{token->getOfferedTriggerSource()};
        for (const OfferedMember &member : token->getOfferedQueue()) {
            sources.insert(qobject_cast<Server_Card *>(member.source.data()));
        }
        EXPECT_EQ(sources.size(), 1) << "a group never mixes two watcher permanents";
    }
}

TEST_F(TriggerMergeFixture, ResolveAllOnAMergedGroupResolvesEveryMemberAndUndoesAsOne)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 3);
    GameEventStorage mergeGes;
    ASSERT_EQ(merge(players[0], offers(players[0]).first(), mergeGes), Response::RespOk);
    Server_Card *group = offers(players[0]).first();
    const int groupId = group->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolveCount(players[0], group, 0, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getId(), groupId);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 3);
}

TEST_F(TriggerMergeFixture, UndoOfAResolveInsideAMergedGroupPutsTheMemberBack)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 3);
    GameEventStorage mergeGes;
    ASSERT_EQ(merge(players[0], offers(players[0]).first(), mergeGes), Response::RespOk);
    Server_Card *group = offers(players[0]).first();
    Server_Card *first = group->getOfferedEventCard();
    GameEventStorage r1;
    ASSERT_EQ(resolve(players[0], group, r1), Response::RespOk);
    EXPECT_EQ(group->getOfferCount(), 2);
    GameEventStorage u1;
    ASSERT_EQ(undoResolve(players[0], u1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 3);
    EXPECT_EQ(offers(players[0]).first()->getOfferedEventCard(), first);
}

TEST_F(TriggerMergeFixture, WithdrawingAnAbsorbedOfferTakesOnlyItsMemberOutOfTheGroup)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 3);
    const QList<Server_Card *> tokens = offers(players[0]);
    const int pid = players[0]->getPlayerId();
    const QList<QPair<int, int>> ids{{pid, tokens[0]->getId()}, {pid, tokens[1]->getId()}, {pid, tokens[2]->getId()}};
    GameEventStorage mergeGes;
    ASSERT_EQ(merge(players[0], tokens[0], mergeGes), Response::RespOk);
    const int survivorId = tokens[0]->getId();
    GameEventStorage ges;
    effectsupport::withdrawOffers(game, {ids[1]}, ges);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 2) << "only the absorbed token's member is gone";
    effectsupport::withdrawOffers(game, {ids[2]}, ges);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 1);
    effectsupport::withdrawOffers(game, {{pid, survivorId}}, ges);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerMergeFixture, DecliningAMergedGroupDeclinesEveryMember)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 3);
    GameEventStorage mergeGes;
    ASSERT_EQ(merge(players[0], offers(players[0]).first(), mergeGes), Response::RespOk);
    Server_Card *group = offers(players[0]).first();
    CardToMove move;
    move.set_card_id(group->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerMergeFixture, WithdrawingAKeptDeclinedOfferRemovesTheWholeToken)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 2);
    GameEventStorage mergeGes;
    ASSERT_EQ(merge(players[0], offers(players[0]).first(), mergeGes), Response::RespOk);
    const int id = offers(players[0]).first()->getId();
    GameEventStorage ges;
    effectsupport::withdrawOffers(game, {{players[0]->getPlayerId(), id}}, ges, true);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "keepUse means the whole token goes";
}

} // namespace

// #2018: a merge never moves an offer past a spell on the stack (CR 405.5).
TEST_F(TriggerMergeFixture, MergeDoesNotReachPastASpellOnTheStack)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 1);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::STACK), nullptr); // a spell between the two offers
    enterSeparately(players[0], 1);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 2);
    GameEventStorage below;
    EXPECT_EQ(merge(players[0], tokens[0], below), Response::RespContextError);
    GameEventStorage above;
    EXPECT_EQ(merge(players[0], tokens[1], above), Response::RespContextError);
    EXPECT_EQ(offers(players[0]).size(), 2) << "both offers keep their places around the spell";
}

// #2018: an offer an undo can still reach (a member already resolved from it) is not merged, so undoing that resolve
// still finds its token.
TEST_F(TriggerMergeFixture, AnOfferAnUndoCanStillReachStaysApart)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 1);
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 2, enterGes), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2);
    Server_Card *group = offers(players[0]).last();
    ASSERT_EQ(group->getOfferCount(), 2);
    GameEventStorage r1;
    ASSERT_EQ(resolve(players[0], group, r1), Response::RespOk);
    ASSERT_EQ(group->getOfferCount(), 1);

    GameEventStorage onGroup;
    EXPECT_EQ(merge(players[0], group, onGroup), Response::RespContextError);
    EXPECT_TRUE(noticeText(onGroup).contains(QStringLiteral("undo"))) << noticeText(onGroup).toStdString();
    GameEventStorage onSingle;
    EXPECT_EQ(merge(players[0], offers(players[0]).first(), onSingle), Response::RespContextError);
    EXPECT_TRUE(noticeText(onSingle).contains(QStringLiteral("an undo can still reach the next offer")))
        << noticeText(onSingle).toStdString();
    ASSERT_EQ(offers(players[0]).size(), 2);

    GameEventStorage u1;
    ASSERT_EQ(undoResolve(players[0], u1), Response::RespOk);
    EXPECT_EQ(group->getOfferCount(), 2) << "the undo found its token and put the member back";
}

// #2600: an OptionalDecider$ offer is held on the decider's stack while the ability's controller is another player.
// An undo the decider can take must still keep the offer out of a merge, just as for the controller's own stack.
TEST_F(TriggerMergeFixture, ADecidersOfferAnUndoCanStillReachStaysApart)
{
    startGame();
    put(players[0], "Test Watcher E");
    enterSeparately(players[1], 1);
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[1], 2, enterGes), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the controller does not hold the decider's offers";
    ASSERT_EQ(offers(players[1]).size(), 2);
    Server_Card *group = offers(players[1]).last();
    ASSERT_EQ(group->getOfferCount(), 2);
    EXPECT_EQ(group->getOfferedEvent().abilityController, players[0]->getPlayerId());
    EXPECT_EQ(group->getOfferedEvent().player, players[1]->getPlayerId());
    GameEventStorage r1;
    ASSERT_EQ(resolve(players[1], group, r1), Response::RespOk);
    ASSERT_EQ(group->getOfferCount(), 1);

    GameEventStorage onGroup;
    EXPECT_EQ(merge(players[1], group, onGroup), Response::RespContextError);
    EXPECT_TRUE(noticeText(onGroup).contains(QStringLiteral("undo"))) << noticeText(onGroup).toStdString();
    GameEventStorage onSingle;
    EXPECT_EQ(merge(players[1], offers(players[1]).first(), onSingle), Response::RespContextError);
    EXPECT_TRUE(noticeText(onSingle).contains(QStringLiteral("an undo can still reach the next offer")))
        << noticeText(onSingle).toStdString();
    ASSERT_EQ(offers(players[1]).size(), 2);

    GameEventStorage u1;
    ASSERT_EQ(undoResolve(players[1], u1), Response::RespOk);
    EXPECT_EQ(group->getOfferCount(), 2) << "the decider's undo found its token and put the member back";
}

// #2018: the walk follows the game-wide stack order, so an opponent's spell between two offers keeps them apart.
TEST_F(TriggerMergeFixture, AnOpponentsSpellBetweenTheOffersStopsTheMerge)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 1);
    Server_Card *bolt = put(players[1], "Test Bear", ZoneNames::STACK);
    ASSERT_NE(bolt, nullptr);
    enterSeparately(players[0], 1);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 2);
    ASSERT_LT(game->globalStackIndexOf(players[0]->getPlayerId(), tokens[0]->getId()),
              game->globalStackIndexOf(players[1]->getPlayerId(), bolt->getId()));
    ASSERT_LT(game->globalStackIndexOf(players[1]->getPlayerId(), bolt->getId()),
              game->globalStackIndexOf(players[0]->getPlayerId(), tokens[1]->getId()));
    GameEventStorage below;
    EXPECT_EQ(merge(players[0], tokens[0], below), Response::RespContextError);
    GameEventStorage above;
    EXPECT_EQ(merge(players[0], tokens[1], above), Response::RespContextError);
    EXPECT_EQ(offers(players[0]).size(), 2) << "both offers keep their places around the opponent's spell";
}

// #2018: an activated ability is not part of the group, so it stops the walk like a spell does.
TEST_F(TriggerMergeFixture, AnActivatedAbilityBetweenTheOffersStopsTheMerge)
{
    startGame();
    put(players[0], "Test Watcher A");
    Server_Card *pinger = put(players[0], "Test Pinger");
    ASSERT_NE(pinger, nullptr);
    enterSeparately(players[0], 1);
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(pinger->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    }
    enterSeparately(players[0], 1);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 3) << "offer, ability, offer";
    ASSERT_TRUE(tokens[1]->isOfferedAbility());
    GameEventStorage below;
    EXPECT_EQ(merge(players[0], tokens[0], below), Response::RespContextError);
    GameEventStorage above;
    EXPECT_EQ(merge(players[0], tokens[2], above), Response::RespContextError);
    EXPECT_EQ(offers(players[0]).size(), 3);
    EXPECT_EQ(tokens[0]->getOfferCount(), 1);
    EXPECT_EQ(tokens[2]->getOfferCount(), 1);
}

// #2018: an offer paused on its controller's question is never taken in by a merge, nor is it the survivor, so the
// question still finds its card.
TEST_F(TriggerMergeFixture, AnOfferWaitingOnAnAnswerIsNotMergedAway)
{
    startGame();
    put(players[0], "Test Watcher C");
    enterSeparately(players[0], 1);
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 2, enterGes), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2);
    Server_Card *single = offers(players[0]).first();
    Server_Card *group = offers(players[0]).last();
    ASSERT_EQ(group->getOfferCount(), 2);
    GameEventStorage askGes;
    ASSERT_EQ(resolve(players[0], group, askGes), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->cardId, group->getId());
    const int promptId = pending->promptId;

    GameEventStorage onSingle;
    EXPECT_EQ(merge(players[0], single, onSingle), Response::RespContextError);
    EXPECT_TRUE(noticeText(onSingle).contains(QStringLiteral("waiting on an answer")))
        << noticeText(onSingle).toStdString();
    GameEventStorage onGroup;
    EXPECT_EQ(merge(players[0], group, onGroup), Response::RespContextError);
    EXPECT_TRUE(noticeText(onGroup).contains(QStringLiteral("waiting on an answer")))
        << noticeText(onGroup).toStdString();

    ASSERT_EQ(offers(players[0]).size(), 2);
    EXPECT_EQ(offers(players[0]).last(), group);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "a merge request leaves the open question alone";
    EXPECT_EQ(game->getPendingResolve()->promptId, promptId);
    EXPECT_EQ(game->getPendingResolve()->cardId, group->getId());
}

// #2018: offers that a resolve still in undo reach put on the stack merge, and undoing that resolve takes their
// members back out of the group they joined.
TEST_F(TriggerMergeFixture, OffersMadeByAnUndoableResolveMergeAndThatUndoStillTakesThemBack)
{
    startGame();
    put(players[0], "Test Watcher A");
    put(players[0], "Test Maker");
    enterSeparately(players[0], 1);
    Server_Card *maker = nullptr;
    for (Server_Card *token : offers(players[0])) {
        if (token->getName() == "Test Maker") {
            maker = token;
        }
    }
    ASSERT_NE(maker, nullptr);
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(maker->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    }
    QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 2) << "the bear's Watcher A offer and the pest's, made by the Maker's resolve";
    ASSERT_EQ(tokens[0]->getName(), QStringLiteral("Test Watcher A"));
    ASSERT_EQ(tokens[1]->getName(), QStringLiteral("Test Watcher A"));

    GameEventStorage mergeGes;
    ASSERT_EQ(merge(players[0], tokens[0], mergeGes), Response::RespOk) << noticeText(mergeGes).toStdString();
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    QMap<QString, int> counts;
    for (Server_Card *token : offers(players[0])) {
        counts[token->getName()] += token->getOfferCount();
    }
    EXPECT_EQ(counts.value("Test Watcher A"), 1) << "only the pest's offer left the group";
    EXPECT_EQ(counts.value("Test Maker"), 1) << "the Maker's offer is back";
}

// #2018: resolve a member, try to merge its token away, then undo to that resolve's point: the merge was refused, so
// the undo still finds the token it names.
TEST_F(TriggerMergeFixture, AMergeThatWouldTakeInATokenAnUndoNamesIsRefused)
{
    startGame();
    put(players[0], "Test Watcher A");
    enterSeparately(players[0], 1);
    GameEventStorage enterGes;
    ASSERT_EQ(enterMany(players[0], 2, enterGes), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2);
    Server_Card *single = offers(players[0]).first();
    Server_Card *group = offers(players[0]).last();
    GameEventStorage r1;
    ASSERT_EQ(resolve(players[0], group, r1), Response::RespOk);
    ASSERT_GT(game->resolveRecordCount(), 0);
    const int recordId = game->resolveRecordAt(game->resolveRecordCount() - 1).id;

    GameEventStorage mergeGes;
    EXPECT_EQ(merge(players[0], single, mergeGes), Response::RespContextError);
    EXPECT_TRUE(noticeText(mergeGes).contains(QStringLiteral("an undo can still reach the next offer")))
        << noticeText(mergeGes).toStdString();
    ASSERT_EQ(offers(players[0]).size(), 2);

    Command_UndoResolve cmd;
    cmd.set_to_record_id(recordId);
    ResponseContainer rc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, undoGes), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2);
    EXPECT_EQ(group->getOfferCount(), 2) << "the undo found its token and put the member back";
    EXPECT_EQ(single->getOfferCount(), 1);

    GameEventStorage again;
    ASSERT_EQ(merge(players[0], single, again), Response::RespOk) << noticeText(again).toStdString();
    ASSERT_EQ(offers(players[0]).size(), 1) << "with the undo spent, nothing holds the group apart";
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 3);
}
