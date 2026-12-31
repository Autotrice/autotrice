/** @file discover_test.cpp
 *  @brief Tests for Cascade (K:Cascade): the keyword expands to a SpellCast trigger on the spell, offered from the
 * stack when the spell is cast from hand; resolving it exiles until a cheaper nonland card, casts or declines it,
 * bottoms the rest, finds nothing in a library of lands/big cards, automation off and undo. Bloodbraid Elf (real
 * script, skipped when FORGE_CARDSFOLDER is unset) is cast and cascaded.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_board_eval.h"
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
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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
    {"rippler", "Name:Test Rippler\nManaCost:2 W\nTypes:Creature Human\nPT:2/1\nK:Ripple:4\n"},
    {"other", "Name:Test Other\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"},
    {"badrip", "Name:Test BadRipple\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nK:Ripple:X\n"},
};

const char *kRealFiles[][2] = {
    {"s/surging_sentinels.txt", "sentinels"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck(bool withReal)
{
    DeckList deck;
    deck.addCard("Test Rippler", "main");
    if (withReal) {
        deck.addCard("Surging Sentinels", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Rippler", "main");
    }
    for (int i = 0; i < 50; ++i) {
        deck.addCard("Test Other", "main");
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

class RippleTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool automate = true;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &real : kRealFiles) {
            const QString text = realScript(real[0]);
            if (!text.isEmpty()) {
                server.library.addScript(real[1], text);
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
            cmd.set_deck(makeDeck(static_cast<bool>(server.library.find("Surging Sentinels"))));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// A client casts the first card called @p name: library -> hand, then Command_MoveCard hand -> stack.
    Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, hand, 0, 0), Response::RespOk);
                Server_Card *card = hand->getCards().first();
                GameCommand command;
                auto *cmd = command.MutableExtension(Command_MoveCard::ext);
                cmd->set_start_player_id(player->getPlayerId());
                cmd->set_start_zone(ZoneNames::HAND);
                cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
                cmd->set_target_player_id(player->getPlayerId());
                cmd->set_target_zone(ZoneNames::STACK);
                cmd->set_x(0);
                cmd->set_y(0);
                ResponseContainer rc(0);
                GameEventStorage castEvents;
                EXPECT_EQ(player->processGameCommand(command, rc, castEvents), Response::RespOk);
                castEvents.sendToGame(game);
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Moves the first card called @p name from the library to the battlefield.
    static Server_Card *placeOnTable(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
            for (Server_Card *moved : table->getCards()) {
                if (moved->getName() == name) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts a card called names[i] at library index i, for each i in turn (the cards above stay untouched).
    static void arrange(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int i = 0; i < names.size(); ++i) {
            const QList<Server_Card *> cards = deck->getCards();
            int from = -1;
            for (int j = i; j < cards.size(); ++j) {
                if (cards[j]->getName() == names[i]) {
                    from = j;
                    break;
                }
            }
            ASSERT_GE(from, 0) << names[i].toStdString();
            if (from == i) {
                continue;
            }
            CardToMove move;
            move.set_card_id(from);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, i, 0), Response::RespOk);
        }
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

} // namespace

TEST_F(RippleTest, TheKeywordExpandsAndIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[0][1]));
    ASSERT_FALSE(script.faces.isEmpty());
    EXPECT_EQ(script.faces[0].triggers.size(), 1);
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].recognised);
    EXPECT_TRUE(support.keywordLines[0].reasons.isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Ripple")), nullptr);
    const rules::CardScript bad = rules::CardScript::parse(QString::fromLatin1(kScripts[2][1]));
    EXPECT_TRUE(bad.faces[0].triggers.isEmpty());
    EXPECT_FALSE(rules::checkSupport(bad.faces[0]).keywordLines[0].reasons.isEmpty());
}

TEST_F(RippleTest, RevealCastsEachSameNameCardFreeAndBottomsTheRest)
{
    startGame();
    Server_Player *p = players[0];
    arrange(p, {"Test Rippler", "Test Rippler", "Test Other", "Test Rippler", "Test Other"}); // the first is cast
    Server_Card *spell = cast(p, "Test Rippler");
    ASSERT_NE(spell, nullptr);
    const QList<int> before = library(p);
    // The top four are Rippler, Other, Rippler, Other (arrange ran before the cast drew one more Rippler out).
    ASSERT_EQ(offers(p).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offers(p)[0], ges), Response::RespOk);
    Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(library(p), before) << "nothing moves until answered";
    GameEventStorage step2;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, step2), Response::RespOk); // reveal
    ask = requestOf(step2);
    ASSERT_TRUE(ask.has_prompt()) << "first same-name card";
    GameEventStorage step3;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, step3), Response::RespOk); // cast
    ask = requestOf(step3);
    ASSERT_TRUE(ask.has_prompt()) << "second same-name card";
    GameEventStorage order;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1}, order), Response::RespOk); // decline
    ask = requestOf(order);
    ASSERT_TRUE(ask.has_prompt()) << "the order of the bottomed cards is the player's choice";
    EXPECT_EQ(ask.prompt().options_size(), 3);
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {2, 0, 1}, done), Response::RespOk);
    const auto notices = noticesOf(done, Event_GameLogNotice::DIG_UNTIL);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].revealed_cards_size(), 4);
    Server_CardZone *stack = p->getZones().value(ZoneNames::STACK);
    EXPECT_NE(stack->getCard(before[0]), nullptr) << "the first Rippler is on the stack";
    EXPECT_EQ(stack->getCard(before[2]), nullptr) << "the declined one is not";
    EXPECT_EQ(p->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
    // CR 702.60a: cast straight from the library, and no card ever visits exile.
    EXPECT_EQ(stack->getCard(before[0])->getCastFromZone(), QString::fromLatin1(ZoneNames::DECK));
    for (const auto *item : done.getGameEventList()) {
        EXPECT_FALSE(QString::fromStdString(item->getGameEvent().DebugString())
                         .contains(QLatin1Char('"') + QString::fromLatin1(ZoneNames::EXILE) + QLatin1Char('"')))
            << "no zone change touches exile";
    }
    QList<int> lib = library(p);
    EXPECT_EQ(lib.mid(0, lib.size() - 3), before.mid(4));
    EXPECT_EQ(lib.mid(lib.size() - 3), (QList<int>{before[3], before[1], before[2]})) << "the chosen order";
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(library(p), before);
    EXPECT_EQ(stack->getCard(before[0]), nullptr);
}

TEST_F(RippleTest, DecliningTheRevealChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    arrange(p, {"Test Rippler", "Test Rippler", "Test Other"});
    cast(p, "Test Rippler");
    const QList<int> before = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offers(p)[0], ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(library(p), before);
    EXPECT_EQ(p->getZones().value(ZoneNames::STACK)->getCard(before[0]), nullptr);
}

TEST_F(RippleTest, AutomationOffOffersNothing)
{
    automate = false;
    startGame();
    cast(players[0], "Test Rippler");
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(RippleTest, RealSurgingSentinelsRipples)
{
    if (realScript("s/surging_sentinels.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    cast(p, "Surging Sentinels");
    EXPECT_EQ(offers(p).size(), 1);
}

TEST_F(RippleTest, EveryCastSpellIsOnTheStackBeforeAnyRippleTrigger)
{
    startGame();
    Server_Player *p = players[0];
    arrange(p, {"Test Rippler", "Test Rippler", "Test Rippler", "Test Other", "Test Other"});
    cast(p, "Test Rippler");
    const QList<int> before = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offers(p)[0], ges), Response::RespOk);
    Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage s2;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, s2), Response::RespOk); // reveal
    ask = requestOf(s2);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage s3;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, s3), Response::RespOk); // cast the first
    ask = requestOf(s3);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage s4;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, s4), Response::RespOk); // cast the second
    ask = requestOf(s4);
    ASSERT_TRUE(ask.has_prompt()) << "order the two bottomed cards";
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    const QList<Server_Card *> stack = p->getZones().value(ZoneNames::STACK)->getCards();
    int lastSpell = -1, firstTrigger = int(stack.size());
    for (int i = 0; i < stack.size(); ++i) {
        if (stack[i]->isOfferedTrigger()) {
            firstTrigger = qMin(firstTrigger, i);
        } else if (stack[i]->getId() == before[0] || stack[i]->getId() == before[1]) {
            lastSpell = i;
        }
    }
    EXPECT_GE(lastSpell, 0);
    EXPECT_LT(lastSpell, firstTrigger) << "CR 603.3: the triggers go on above both cast spells";
    EXPECT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(library(p), before);
}

TEST(ReadAmountTest, PlainIntegerFallbackAndUnreadable)
{
    const EffectPlanContext ctx;
    const auto link = rules::ScriptAbility::parse(QStringLiteral("DB$ Ripple | Multiplier$ 3 | Amount$ X"));
    const auto plain = effectsupport::readAmount(link, QStringLiteral("Multiplier"), ctx);
    ASSERT_TRUE(plain.has_value());
    EXPECT_EQ(plain->value, 3);
    EXPECT_FALSE(plain->computed);
    const auto fallback = effectsupport::readAmount(link, QStringLiteral("Missing"), ctx, QStringLiteral("2"));
    ASSERT_TRUE(fallback.has_value());
    EXPECT_EQ(fallback->value, 2);
    // X with no script to work it out is unknown, never 0.
    EXPECT_FALSE(effectsupport::readAmount(link, QStringLiteral("Amount"), ctx).has_value());
}
