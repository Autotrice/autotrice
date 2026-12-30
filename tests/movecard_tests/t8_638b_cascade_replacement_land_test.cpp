/** @file t8_638b_cascade_replacement_land_test.cpp
 *  @brief t8-638b: a cascade replacement line (Averna, the Chaos Bloom style: "as you cascade, you may put a land
 *         card from among the exiled cards onto the battlefield tapped") is read, and the cascade handler offers the
 * land pick before the cast question. No land among the exiled cards means no land question.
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
    {"cascader", "Name:Test Cascader\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\nK:Cascade\n"},
    {"cascader2", "Name:Test Double Cascader\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\nK:Cascade\nK:Cascade\n"},
    {"averna", "Name:Test Averna\nManaCost:G U R\nTypes:Legendary Creature Elemental Shaman\nPT:4/2\n"
               "R:Event$ Cascade | ValidPlayer$ You | ActiveZones$ Battlefield | ReplaceWith$ DBLand | "
               "ReplacementResult$ Updated\n"
               "SVar:DBLand:DB$ ChangeZone | Hidden$ True | Origin$ Exile | ChooseFromDefined$ ReplacedCards.Land | "
               "ChangeNum$ 1 | "
               "Destination$ Battlefield | Tapped$ True\n"},
    {"averna2", "Name:Test Averna Twin\nManaCost:G U R\nTypes:Legendary Creature Elemental Shaman\nPT:4/2\n"
                "R:Event$ Cascade | ValidPlayer$ You | ActiveZones$ Battlefield | ReplaceWith$ DBLand | "
                "ReplacementResult$ Updated\n"
                "SVar:DBLand:DB$ ChangeZone | Hidden$ True | Origin$ Exile | ChooseFromDefined$ ReplacedCards.Land | "
                "ChangeNum$ 1 | "
                "Destination$ Battlefield | Tapped$ True\n"},
    {"untapper", "Name:Test Untapper\nManaCost:2 G\nTypes:Enchantment\n"
                 "R:Event$ Moved | ValidCard$ Land.YouCtrl | Destination$ Battlefield | ReplaceWith$ ETBUntapped | "
                 "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                 "SVar:ETBUntapped:DB$ Untap | ETB$ True | Defined$ ReplacedCard\n"},
    {"priest", "Name:Test Priest\nManaCost:1 W\nTypes:Creature Cleric\nPT:2/2\n"
               "R:Event$ Moved | ValidCard$ Land | Destination$ Battlefield | ReplaceWith$ DBExile | "
               "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
               "SVar:DBExile:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ All | Destination$ Exile\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"cheap", "Name:Test Cheap\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"big", "Name:Test Big\nManaCost:4 G G\nTypes:Creature Wurm\nPT:6/6\n"},
    {"watcher", "Name:Test Cast Watcher\nManaCost:5\nTypes:Artifact\n"
                "T:Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Cascader", "Test Double Cascader", "Test Cast Watcher", "Test Averna",
                             "Test Averna Twin", "Test Untapper", "Test Priest"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Big", "main");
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

class CascadeLandTest : public ::testing::Test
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

TEST_F(CascadeLandTest, TheLineIsReadAndAppliedAndTheFaceIsSupported)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[2][1]));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.replacements.size(), 1);
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements[0]);
    EXPECT_EQ(spec.kind, rules::ReplacementSpec::CascadeLandLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_TRUE(spec.events & rules::ReplacementSpec::CascadeEvent);
    const rules::FaceSupport support = rules::checkSupport(face);
    EXPECT_FALSE(support.vetoedByReplacement) << support.vetoReasons.join(",").toStdString();
}

TEST_F(CascadeLandTest, AnotherBodyOrRecipientStaysUnsupported)
{
    const auto kindOf = [](const char *change, const char *line) {
        const QString text = QStringLiteral("Name:T\nTypes:Creature Elf\nPT:1/1\nR:Event$ Cascade | ") +
                             QString::fromLatin1(line) + QStringLiteral("\nSVar:DBLand:DB$ ChangeZone | ") +
                             QString::fromLatin1(change) + QLatin1Char('\n');
        const rules::CardScript script = rules::CardScript::parse(text);
        return rules::ReplacementSpec::parse(script.faces[0], script.faces[0].replacements[0]).kind;
    };
    const char *line = "ValidPlayer$ You | ActiveZones$ Battlefield | ReplaceWith$ DBLand | ReplacementResult$ Updated";
    const char *body = "Hidden$ True | Origin$ Exile | ChooseFromDefined$ ReplacedCards.Land | ChangeNum$ 1 | "
                       "Destination$ Battlefield | Tapped$ True";
    EXPECT_EQ(kindOf(body, line), rules::ReplacementSpec::CascadeLandLine);
    EXPECT_NE(kindOf("Hidden$ True | Origin$ Exile | ChooseFromDefined$ ReplacedCards.Land | ChangeNum$ 1 | "
                     "Destination$ Hand",
                     line),
              rules::ReplacementSpec::CascadeLandLine);
    EXPECT_NE(kindOf(body, "ValidPlayer$ Opponent | ActiveZones$ Battlefield | ReplaceWith$ DBLand | "
                           "ReplacementResult$ Updated"),
              rules::ReplacementSpec::CascadeLandLine);
}

TEST_F(CascadeLandTest, ALandAmongTheExiledCardsCanEnterTappedThenTheCastIsStillAsked)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *averna = placeOnTable(p, "Test Averna");
    ASSERT_NE(averna, nullptr);
    arrange(p, {"Test Big", "Test Forest", "Test Cheap", "Test Cheap"});
    Server_Card *spell = cast(p, "Test Cascader");
    ASSERT_NE(spell, nullptr);
    const QList<int> before = library(p);
    ASSERT_EQ(offers(p).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offers(p)[0], ges), Response::RespOk);
    const Event_PromptRequest landAsk = requestOf(ges);
    ASSERT_TRUE(landAsk.has_prompt());
    EXPECT_EQ(landAsk.prompt().options_size(), 2) << "the land and 'no land'";
    EXPECT_EQ(library(p), before) << "nothing moves until answered";
    GameEventStorage second;
    ASSERT_EQ(answer(p, landAsk.prompt().prompt_id(), {0}, second), Response::RespOk);
    const Event_PromptRequest castAsk = requestOf(second);
    ASSERT_TRUE(castAsk.has_prompt()) << "the cast question still follows";
    GameEventStorage done;
    ASSERT_EQ(answer(p, castAsk.prompt().prompt_id(), {0}, done), Response::RespOk);
    Server_Card *land = p->getZones().value(ZoneNames::TABLE)->getCard(before[1]);
    ASSERT_NE(land, nullptr) << "the forest is on the battlefield";
    EXPECT_TRUE(land->getTapped());
    EXPECT_NE(p->getZones().value(ZoneNames::STACK)->getCard(before[2]), nullptr) << "the cheap card is cast";
    EXPECT_EQ(p->getZones().value(ZoneNames::EXILE)->getCards().size(), 0);
    const QList<int> lib = library(p);
    EXPECT_FALSE(lib.contains(before[1])) << "the land is not put on the bottom";
    EXPECT_TRUE(lib.contains(before[0]));
}

TEST_F(CascadeLandTest, DecliningTheLandKeepsItOnTheBottom)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(placeOnTable(p, "Test Averna"), nullptr);
    arrange(p, {"Test Forest", "Test Cheap"});
    ASSERT_NE(cast(p, "Test Cascader"), nullptr);
    const QList<int> before = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offers(p)[0], ges), Response::RespOk);
    const Event_PromptRequest landAsk = requestOf(ges);
    ASSERT_TRUE(landAsk.has_prompt());
    GameEventStorage second;
    ASSERT_EQ(answer(p, landAsk.prompt().prompt_id(), {1}, second), Response::RespOk);
    const Event_PromptRequest castAsk = requestOf(second);
    ASSERT_TRUE(castAsk.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(p, castAsk.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(p->getZones().value(ZoneNames::TABLE)->getCard(before[0]), nullptr);
    EXPECT_TRUE(library(p).contains(before[0]));
    EXPECT_TRUE(library(p).contains(before[1]));
}

TEST_F(CascadeLandTest, NoLandAmongTheExiledCardsAsksNoLandQuestion)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(placeOnTable(p, "Test Averna"), nullptr);
    arrange(p, {"Test Big", "Test Cheap"});
    ASSERT_NE(cast(p, "Test Cascader"), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offers(p)[0], ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(ask.prompt().options(0).label(), "Cast it without paying its mana cost")
        << "the first question is the cast one";
}

TEST_F(CascadeLandTest, WithoutAvernaThereIsNoLandQuestion)
{
    startGame();
    Server_Player *p = players[0];
    arrange(p, {"Test Forest", "Test Cheap"});
    ASSERT_NE(cast(p, "Test Cascader"), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offers(p)[0], ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_TRUE(ask.has_prompt());
    EXPECT_EQ(ask.prompt().options(0).label(), "Cast it without paying its mana cost");
}

TEST_F(CascadeLandTest, AnEntersUntappedLineOverridesTheCascadeTappedLand)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(placeOnTable(p, "Test Averna"), nullptr);
    ASSERT_NE(placeOnTable(p, "Test Untapper"), nullptr);
    arrange(p, {"Test Forest", "Test Cheap"});
    ASSERT_NE(cast(p, "Test Cascader"), nullptr);
    const QList<int> before = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offers(p)[0], ges), Response::RespOk);
    const Event_PromptRequest landAsk = requestOf(ges);
    ASSERT_TRUE(landAsk.has_prompt());
    GameEventStorage second;
    ASSERT_EQ(answer(p, landAsk.prompt().prompt_id(), {0}, second), Response::RespOk);
    const Event_PromptRequest castAsk = requestOf(second);
    ASSERT_TRUE(castAsk.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(p, castAsk.prompt().prompt_id(), {1}, done), Response::RespOk);
    Server_Card *land = p->getZones().value(ZoneNames::TABLE)->getCard(before[0]);
    ASSERT_NE(land, nullptr);
    EXPECT_FALSE(land->getTapped()) << "an enters-untapped line overrides the tapped entry (CR 614.1d/616.1)";
}

TEST_F(CascadeLandTest, AReplacementOfTheLandEnteringKeepsTheCascadeManual)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(placeOnTable(p, "Test Averna"), nullptr);
    ASSERT_NE(placeOnTable(p, "Test Priest"), nullptr);
    arrange(p, {"Test Forest", "Test Cheap"});
    ASSERT_NE(cast(p, "Test Cascader"), nullptr);
    const QList<int> before = library(p);
    GameEventStorage ges;
    resolve(p, offers(p)[0], ges);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(library(p), before) << "nothing was exiled";
}

TEST_F(CascadeLandTest, TwoLandLinesEachOfferALand)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(placeOnTable(p, "Test Averna"), nullptr);
    ASSERT_NE(placeOnTable(p, "Test Averna Twin"), nullptr);
    arrange(p, {"Test Forest", "Test Forest", "Test Cheap"});
    ASSERT_NE(cast(p, "Test Cascader"), nullptr);
    const QList<int> before = library(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, offers(p)[0], ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_TRUE(first.has_prompt());
    GameEventStorage second;
    ASSERT_EQ(answer(p, first.prompt().prompt_id(), {0}, second), Response::RespOk);
    const Event_PromptRequest again = requestOf(second);
    ASSERT_TRUE(again.has_prompt());
    EXPECT_EQ(again.prompt().options_size(), 2) << "the other forest and 'no land'";
    GameEventStorage third;
    ASSERT_EQ(answer(p, again.prompt().prompt_id(), {0}, third), Response::RespOk);
    const Event_PromptRequest castAsk = requestOf(third);
    ASSERT_TRUE(castAsk.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(p, castAsk.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_NE(p->getZones().value(ZoneNames::TABLE)->getCard(before[0]), nullptr);
    EXPECT_NE(p->getZones().value(ZoneNames::TABLE)->getCard(before[1]), nullptr);
}
