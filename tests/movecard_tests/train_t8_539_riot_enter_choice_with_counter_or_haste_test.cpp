/** @file t5_repl_etb_prompts_test.cpp
 *  @brief T5B: `R:Event$ Moved | Destination$ Battlefield | ReplaceWith$ <SVar>` enter questions: a devour-like
 *         sacrifice that gives counters, a choice between self-Clone forms and an enters-as-a-copy gated by
 *         CheckSVar. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

// This test is standalone (not in grouped-tests.cmake), so it provides the rng the server library references.
RNG_Abstract *rng = nullptr;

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    // Zhur-Taa Goblin: a plain Riot keyword.
    {"goblin", "Name:Test Riot Goblin\nManaCost:R G\nTypes:Creature Goblin Berserker\nPT:2/2\nK:Riot\n"},
    // A card with Riot and another enters choice: stays manual (several).
    {"twice", "Name:Test Riot Twice\nManaCost:R G\nTypes:Creature Goblin\nPT:2/2\nK:Riot\nK:Riot\n"},
    // A face that already uses the SVar name: the keyword is not expanded.
    {"clash", "Name:Test Riot Clash\nManaCost:R G\nTypes:Creature Goblin\nPT:2/2\nK:Riot\n"
              "SVar:RiotChoice:DB$ Draw | NumCards$ 1\n"},
    // Hardened Scales: one more counter.
    {"scales", "Name:Test Scales\nManaCost:G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ Hardened Scales\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | "
               "Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Riot Goblin", "Test Riot Twice", "Test Riot Clash", "Test Scales"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 45; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RiotTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        startGame();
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone, bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        if (faceDown) {
            cmd->mutable_cards_to_move()->mutable_card(0)->set_face_down(true);
        }
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        EXPECT_EQ(send(player, command), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to the battlefield.
    Server_Card *put(Server_Player *player, const QString &name, bool faceDown = false)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, ZoneNames::TABLE, faceDown);
    }

    int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            count += card->getName() == name ? 1 : 0;
        }
        return count;
    }

    /// Answers the open prompt with @p options (empty: decline).
    Response::ResponseCode answer(Server_Player *player, std::initializer_list<unsigned> options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending ? pending->promptId : 0);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        return send(player, command);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    bool hasHaste(const Server_Card *card)
    {
        return combatKeywordsOf(server.library, card).contains(QStringLiteral("Haste"));
    }
};

int p1p1(const Server_Card *card)
{
    return card->getCounter(const_cast<Server_Card *>(card)->counterIdForType(QStringLiteral("+1/+1")));
}

} // namespace

TEST_F(RiotTest, RiotParsesIntoAReadableChoiceOfCounterOrHaste)
{
    const auto lookup = server.library.find(QStringLiteral("Test Riot Goblin"));
    ASSERT_NE(lookup.script, nullptr);
    const rules::CardFace &face = lookup.script->faces[lookup.face];
    const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(face);
    EXPECT_TRUE(spec.isReadable());
    EXPECT_EQ(spec.branchSvars, (QStringList{"RiotCounter", "RiotHaste"}));
    const rules::FaceSupport support = rules::checkSupport(face);
    bool seen = false;
    for (const rules::KeywordSupport &kw : support.keywordLines) {
        if (kw.family == QLatin1String("Riot")) {
            seen = true;
            EXPECT_TRUE(kw.recognised);
            EXPECT_TRUE(kw.reasons.isEmpty());
        }
    }
    EXPECT_TRUE(seen);
}

TEST_F(RiotTest, ASecondRiotOrAClashingSvarStaysManual)
{
    const auto twice = server.library.find(QStringLiteral("Test Riot Twice"));
    ASSERT_NE(twice.script, nullptr);
    const rules::CardFace &twiceFace = twice.script->faces[twice.face];
    EXPECT_FALSE(rules::EtbChooseSpec::parse(twiceFace).present);
    EXPECT_FALSE(twiceFace.svars.contains(QStringLiteral("RiotChoice")));
    for (const rules::KeywordSupport &kw : rules::checkSupport(twiceFace).keywordLines) {
        if (kw.family == QLatin1String("Riot")) {
            EXPECT_TRUE(kw.reasons.contains(QStringLiteral("keyword:Riot.shape")));
        }
    }
    const auto clash = server.library.find(QStringLiteral("Test Riot Clash"));
    ASSERT_NE(clash.script, nullptr);
    EXPECT_FALSE(rules::EtbChooseSpec::parse(clash.script->faces[clash.face]).present);
}

TEST_F(RiotTest, ChoosingTheCounterMakesItAThreeByThree)
{
    Server_Card *goblin = put(players[0], "Test Riot Goblin");
    ASSERT_NE(goblin, nullptr);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_TRUE(pending->enterChoice);
    ASSERT_EQ(pending->spec.options.size(), 2);
    EXPECT_EQ(pending->spec.options[0].label, QString("+1/+1 counter"));
    EXPECT_EQ(pending->spec.options[1].label, QString("Haste"));
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p1p1(goblin), 1);
    EXPECT_EQ(goblin->getPT(), QString("3/3"));
    EXPECT_FALSE(goblin->hasEnterHaste());
    EXPECT_FALSE(hasHaste(goblin));
}

TEST_F(RiotTest, ChoosingHasteGivesHasteAndNoCounter)
{
    Server_Card *goblin = put(players[0], "Test Riot Goblin");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    EXPECT_EQ(p1p1(goblin), 0);
    EXPECT_EQ(goblin->getPT(), QString("2/2"));
    EXPECT_TRUE(goblin->hasEnterHaste());
    EXPECT_TRUE(hasHaste(goblin));
}

TEST_F(RiotTest, OneUndoReversesEachChoice)
{
    Server_Card *a = put(players[0], "Test Riot Goblin");
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    ASSERT_EQ(p1p1(a), 1);
    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(p1p1(a), 0);

    Server_Card *b = put(players[1], "Test Riot Goblin");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], {1}), Response::RespOk);
    ASSERT_TRUE(b->hasEnterHaste());
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_FALSE(b->hasEnterHaste());
    EXPECT_FALSE(hasHaste(b));
}

TEST_F(RiotTest, TheHasteIsLostWhenItLeavesTheBattlefield)
{
    Server_Card *goblin = put(players[0], "Test Riot Goblin");
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    Server_Card *back = move(players[0], goblin, ZoneNames::HAND);
    ASSERT_NE(back, nullptr);
    EXPECT_FALSE(back->hasEnterHaste());
}

TEST_F(RiotTest, TheCounterCountsHardenedScales)
{
    put(players[0], "Test Scales");
    Server_Card *goblin = put(players[0], "Test Riot Goblin");
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(p1p1(goblin), 2);
}

namespace
{
Server_Card *tableNamed(Server_Player *player, const QString &name)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == name) {
            return card;
        }
    }
    return nullptr;
}

/// Moves the first card called @p name from hand or library onto the stack.
Server_Card *toStack(Server_Player *player, const QString &name)
{
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
    for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
        Server_CardZone *source = player->getZones().value(from);
        const QList<Server_Card *> cards = source->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            CardToMove cardMove;
            cardMove.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
            GameEventStorage ges;
            const QList<Server_Card *> before = stack->getCards();
            EXPECT_EQ(player->moveCard(ges, source, {&cardMove}, stack, 0, 0), Response::RespOk);
            for (Server_Card *moved : stack->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
    }
    return nullptr;
}

Response::ResponseCode resolveSpell(Server_Player *player, Server_Card *card)
{
    Command_ResolveCard cmd;
    cmd.set_card_id(card->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdResolveCard(cmd, rc, ges);
}
} // namespace

// The spell-resolve path (EnterBatch::planPreMove / commitPreMove) asks and applies the Riot choice too.
TEST_F(RiotTest, ResolvingTheCreatureSpellAsksAndAppliesTheCounter)
{
    Server_Card *spell = toStack(players[0], "Test Riot Goblin");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveSpell(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 2);
    ASSERT_EQ(answer(players[0], {0}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Server_Card *goblin = tableNamed(players[0], "Test Riot Goblin");
    ASSERT_NE(goblin, nullptr);
    EXPECT_EQ(p1p1(goblin), 1);
    EXPECT_FALSE(goblin->hasEnterHaste());
}

TEST_F(RiotTest, ResolvingTheCreatureSpellAsksAndAppliesHaste)
{
    Server_Card *spell = toStack(players[0], "Test Riot Goblin");
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveSpell(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], {1}), Response::RespOk);
    Server_Card *goblin = tableNamed(players[0], "Test Riot Goblin");
    ASSERT_NE(goblin, nullptr);
    EXPECT_EQ(p1p1(goblin), 0);
    EXPECT_TRUE(goblin->hasEnterHaste());
}
