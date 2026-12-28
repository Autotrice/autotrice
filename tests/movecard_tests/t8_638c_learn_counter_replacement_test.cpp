/** @file t8_638c_learn_counter_replacement_test.cpp
 *  @brief t8-638c: a Learn replacement line (Retriever Phoenix: "as long as it is in your graveyard, if you would
 *         learn, you may instead return it to the battlefield") is read, and the learn handler asks and applies it.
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
#include <libcockatrice/rules/replacement_spec.h>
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
    {"phoenix", "Name:Test Phoenix\nManaCost:3 R\nTypes:Creature Phoenix\nPT:2/2\nK:Flying\n"
                "R:Event$ Learn | ActiveZones$ Graveyard | ValidPlayer$ You | Optional$ True | ReplaceWith$ Return | "
                "IsPresent$ Card.Self | PresentZone$ Graveyard | Description$ x\n"
                "SVar:Return:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield\n"},
    {"phoenix2", "Name:Test Phoenix Twin\nManaCost:3 R\nTypes:Creature Phoenix\nPT:2/2\n"
                 "R:Event$ Learn | ActiveZones$ Graveyard | ValidPlayer$ You | Optional$ True | ReplaceWith$ Return | "
                 "IsPresent$ Card.Self | PresentZone$ Graveyard\n"
                 "SVar:Return:DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield\n"},
    {"odd", "Name:Test Odd Learner\nManaCost:3 R\nTypes:Creature Imp\nPT:2/2\n"
            "R:Event$ Learn | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Odd\n"
            "SVar:Odd:DB$ GainLife | LifeAmount$ 1\n"},
    {"cage", "Name:Test Cage\nManaCost:2\nTypes:Artifact\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | Origin$ Graveyard | Destination$ Battlefield | ValidLKI$ "
             "Creature | Prevent$ True | Layer$ CantHappen\n"},
    {"learner", "Name:Test Learner\nManaCost:G\nTypes:Sorcery\nA:SP$ Learn | Cost$ G\n"},
    {"cheap", "Name:Test Cheap\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Phoenix", "Test Phoenix Twin", "Test Odd Learner", "Test Learner", "Test Cage"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Cheap", "main");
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

class LearnReplacementTest : public ::testing::Test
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
            cmd.set_deck(makeDeck());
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *putIn(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
            return to->getCards().last();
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
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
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

TEST_F(LearnReplacementTest, TheLineIsReadAndAppliedAndTheFaceIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[0][1]));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.replacements.size(), 1);
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements[0]);
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::LearnReturnLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_TRUE(spec.events & rules::ReplacementSpec::LearnEvent);
    const rules::FaceSupport support = rules::checkSupport(face);
    EXPECT_FALSE(support.vetoedByReplacement) << support.vetoReasons.join(",").toStdString();
}

TEST_F(LearnReplacementTest, AnotherBodyOrRecipientStaysUnsupported)
{
    const auto kindOf = [](const char *body, const char *line) {
        const QString text = QStringLiteral("Name:T\nTypes:Creature Elf\nPT:1/1\nR:Event$ Learn | ") +
                             QString::fromLatin1(line) + QStringLiteral("\nSVar:Return:") + QString::fromLatin1(body) +
                             QLatin1Char('\n');
        const rules::CardScript script = rules::CardScript::parse(text);
        return rules::ReplacementSpec::parse(script.faces[0], script.faces[0].replacements[0]).kind;
    };
    const char *line = "ActiveZones$ Graveyard | ValidPlayer$ You | Optional$ True | ReplaceWith$ Return";
    const char *body = "DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield";
    EXPECT_EQ(kindOf(body, line), rules::ReplacementSpec::LearnReturnLine);
    EXPECT_NE(kindOf("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Hand", line),
              rules::ReplacementSpec::LearnReturnLine);
    EXPECT_NE(kindOf(body, "ActiveZones$ Graveyard | ValidPlayer$ Opponent | Optional$ True | ReplaceWith$ Return"),
              rules::ReplacementSpec::LearnReturnLine);
    EXPECT_NE(kindOf(body, "ActiveZones$ Graveyard | ValidPlayer$ You | ReplaceWith$ Return"),
              rules::ReplacementSpec::LearnReturnLine)
        << "a mandatory line is not this one";
}

TEST_F(LearnReplacementTest, AcceptingReturnsThePhoenixInsteadOfLearning)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *phoenix = putIn(p, "Test Phoenix", ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    Server_Card *spell = cast(p, "Test Learner");
    ASSERT_NE(spell, nullptr);
    const int handBefore = p->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(p->getZones().value(ZoneNames::GRAVE)->getCard(phoenix->getId()), phoenix)
        << "nothing moves until answered";
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_NE(p->getZones().value(ZoneNames::TABLE)->getCard(phoenix->getId()), nullptr);
    EXPECT_EQ(p->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore)
        << "no learn: nothing drawn or fetched";
    EXPECT_FALSE(requestOf(done).has_prompt()) << "the learn question is not asked";
}

TEST_F(LearnReplacementTest, DecliningLearnsAsUsual)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *phoenix = putIn(p, "Test Phoenix", ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    ASSERT_NE(putIn(p, "Test Cheap", ZoneNames::HAND), nullptr); // something to rummage
    Server_Card *spell = cast(p, "Test Learner");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage second;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1}, second), Response::RespOk);
    const Event_PromptRequest learn = requestOf(second);
    ASSERT_TRUE(learn.has_prompt()) << "the learn question follows";
    EXPECT_EQ(learn.prompt().text(), "Learn");
    EXPECT_EQ(p->getZones().value(ZoneNames::GRAVE)->getCard(phoenix->getId()), phoenix);
}

TEST_F(LearnReplacementTest, UndoPutsThePhoenixBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *phoenix = putIn(p, "Test Phoenix", ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    Server_Card *spell = cast(p, "Test Learner");
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    ASSERT_NE(p->getZones().value(ZoneNames::TABLE)->getCard(phoenix->getId()), nullptr);
    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_NE(p->getZones().value(ZoneNames::GRAVE)->getCard(phoenix->getId()), nullptr);
    EXPECT_EQ(p->getZones().value(ZoneNames::TABLE)->getCard(phoenix->getId()), nullptr);
}

TEST_F(LearnReplacementTest, WithoutAPhoenixInTheGraveyardThereIsNoReplacementQuestion)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(putIn(p, "Test Phoenix", ZoneNames::HAND), nullptr);
    Server_Card *spell = cast(p, "Test Learner");
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(ask.prompt().text(), "Learn");
}

TEST_F(LearnReplacementTest, AnOpponentsPhoenixDoesNotApply)
{
    startGame();
    ASSERT_NE(putIn(players[1], "Test Phoenix", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(putIn(players[0], "Test Cheap", ZoneNames::HAND), nullptr);
    Server_Card *spell = cast(players[0], "Test Learner");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(ask.prompt().text(), "Learn");
}

TEST_F(LearnReplacementTest, TwoPhoenixesAskInTurnAndTheFirstYesEndsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *a = putIn(p, "Test Phoenix", ZoneNames::GRAVE);
    Server_Card *b = putIn(p, "Test Phoenix Twin", ZoneNames::GRAVE);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    Server_Card *spell = cast(p, "Test Learner");
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_TRUE(first.has_prompt());
    GameEventStorage second;
    ASSERT_EQ(answer(p, first.prompt().prompt_id(), {1}, second), Response::RespOk);
    const Event_PromptRequest again = requestOf(second);
    ASSERT_TRUE(again.has_prompt());
    EXPECT_NE(again.prompt().text(), "Learn") << "the other Phoenix is asked about";
    GameEventStorage done;
    ASSERT_EQ(answer(p, again.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(p->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_FALSE(requestOf(done).has_prompt());
}

TEST_F(LearnReplacementTest, AnotherLearnLineKeepsTheLearnManual)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(putIn(p, "Test Odd Learner", ZoneNames::TABLE), nullptr);
    Server_Card *spell = cast(p, "Test Learner");
    GameEventStorage ges;
    resolve(p, spell, ges);
    EXPECT_FALSE(requestOf(ges).has_prompt());
}

TEST_F(LearnReplacementTest, AGraveyardEntryBlockerKeepsTheReturnManual)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *phoenix = putIn(p, "Test Phoenix", ZoneNames::GRAVE);
    ASSERT_NE(phoenix, nullptr);
    ASSERT_NE(putIn(players[1], "Test Cage", ZoneNames::TABLE), nullptr);
    Server_Card *spell = cast(p, "Test Learner");
    GameEventStorage ges;
    resolve(p, spell, ges);
    const Event_PromptRequest ask = requestOf(ges);
    EXPECT_FALSE(ask.has_prompt() && ask.prompt().text() != "Learn") << "the return is not offered";
    EXPECT_EQ(p->getZones().value(ZoneNames::TABLE)->getCard(phoenix->getId()), nullptr);
    EXPECT_EQ(p->getZones().value(ZoneNames::GRAVE)->getCard(phoenix->getId()), phoenix);
}
