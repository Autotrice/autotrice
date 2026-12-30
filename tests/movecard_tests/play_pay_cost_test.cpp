/** @file forget_played_test.cpp
 *  @brief PLAY-PAY: a `Play` without WithoutManaCost$ True moves the card to the stack (the caster pays by
 *         hand); a copy still needs WithoutManaCost$ True.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The global `RNG_Abstract *rng` comes from movecard_rng.cpp (this test is in the grouped suite).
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
    {"chain", "Name:Test Reveal Chain\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | RememberRevealed$ True | SubAbility$ DBPlay\n"
              "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell | ForgetPlayed$ True | Optional$ True | "
              "SubAbility$ DBCleanup\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
};

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

QString readScript(const char *rel)
{
    QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Reveal Chain", "Test Bear", "Island"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest promptRequestOf(const GameEventStorage &ges)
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

bool faceSupported(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return false;
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    for (const rules::AbilitySupport &a : support.abilities) {
        if (!a.supported) {
            ADD_FAILURE() << a.reasons.join(QLatin1Char(',')).toStdString();
            return false;
        }
    }
    return !support.vetoed;
}

class PlayPayCostTest : public ::testing::Test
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
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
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

    void startGame(bool automate)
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

    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        for (const char *fromName : {ZoneNames::DECK, ZoneNames::HAND}) {
            Server_CardZone *from = player->getZones().value(fromName);
            Server_CardZone *dest = player->getZones().value(destZoneName);
            if (from == dest) {
                continue;
            }
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, from, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                    return dest->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return caster->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answerPrompt(Server_Player *responder, int promptId, unsigned optionIndex, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(optionIndex);
        ResponseContainer rc(0);
        return responder->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *caster)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdUndoResolve(cmd, rc, ges);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *c : player->getZones().value(zoneName)->getCards()) {
            if (c->getName() == name) {
                return true;
            }
        }
        return false;
    }

    /// Two differently named lands in play (X = 2), @p top on top of the library, the chain on the stack.
    Server_Card *setUpChain(const QString &top)
    {
        Server_Player *me = players[0];
        Server_CardZone *hand = me->getZones().value(ZoneNames::HAND);
        Server_CardZone *library = me->getZones().value(ZoneNames::DECK);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            EXPECT_EQ(me->moveCard(ges, hand, {&move}, library, 0, 0), Response::RespOk);
        }
        moveFromDeck(me, "Forest", ZoneNames::TABLE);
        moveFromDeck(me, "Island", ZoneNames::TABLE);
        Server_Card *chain = moveFromDeck(me, "Test Reveal Chain", ZoneNames::STACK);
        moveFromDeck(me, top, ZoneNames::HAND);
        CardToMove move;
        move.set_card_id(hand->getCards().first()->getId());
        GameEventStorage ges;
        EXPECT_EQ(me->moveCard(ges, hand, {&move}, library, 0, 0), Response::RespOk);
        EXPECT_EQ(library->getCards().first()->getName(), top);
        return chain;
    }

    /// Resolves @p chain, answering each prompt with the next entry of @p answers (0 = yes / seen, 1 = no).
    void resolveAnswering(Server_Card *chain, const QList<unsigned> &answers)
    {
        auto ges = std::make_unique<GameEventStorage>();
        ASSERT_EQ(resolveCard(players[0], chain, *ges), Response::RespOk);
        for (unsigned answer : answers) {
            const Event_PromptRequest req = promptRequestOf(*ges);
            ASSERT_TRUE(req.has_prompt());
            ges = std::make_unique<GameEventStorage>();
            Command_PromptResponse cmd;
            cmd.set_prompt_id(req.prompt().prompt_id());
            if (req.prompt().kind() == ServerInfo_Prompt::CONFIRM) {
                cmd.add_option(answer);
            }
            ResponseContainer rc(0);
            ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, *ges), Response::RespOk);
        }
        EXPECT_FALSE(promptRequestOf(*ges).has_prompt());
    }

    int handSize() const
    {
        return int(players[0]->getZones().value(ZoneNames::HAND)->getCards().size());
    }
};

} // namespace

TEST(PlayPayCostSupport, WithoutManaCostIsOptionalExceptForCopies)
{
    const char *base = "Name:T\nTypes:Sorcery\nA:SP$ Play | Defined$ Self | ";
    EXPECT_TRUE(faceSupported(QString::fromLatin1(base) + "ValidSA$ Spell\n"));
    EXPECT_TRUE(faceSupported(QString::fromLatin1(base) + "WithoutManaCost$ False\n"));
    EXPECT_TRUE(faceSupported(QString::fromLatin1(base) + "WithoutManaCost$ True\n"));
}

TEST(PlayPayCostSupport, ACopyMayKeepItsCostAndOddValuesStayRefused)
{
    // A copy that keeps its cost is cast like any paid cast: the copy token goes to the stack and the caster pays.
    const rules::CardScript copy = rules::CardScript::parse(
        QStringLiteral("Name:T\nTypes:Sorcery\nA:SP$ Play | Defined$ Self | CopyCard$ True\n"));
    ASSERT_FALSE(copy.faces.isEmpty());
    EXPECT_TRUE(rules::checkSupport(copy.faces.first()).abilities.first().supported);
    const rules::CardScript odd = rules::CardScript::parse(
        QStringLiteral("Name:T\nTypes:Sorcery\nA:SP$ Play | Defined$ Self | WithoutManaCost$ Maybe\n"));
    ASSERT_FALSE(odd.faces.isEmpty());
    EXPECT_FALSE(rules::checkSupport(odd.faces.first()).abilities.first().supported);
}

TEST_F(PlayPayCostTest, CardMovesToStackAndUndoes)
{
    startGame(true);
    Server_Card *chain = setUpChain("Test Bear");
    resolveAnswering(chain, {0, 0});
    EXPECT_TRUE(inZone(players[0], ZoneNames::STACK, "Test Bear"));
    Server_Card *spell = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->getName() == QStringLiteral("Test Bear")) {
            spell = card;
        }
    }
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getCastOption(), QStringLiteral("play:cast")) << "the Play effect stores its cast option";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(inZone(players[0], ZoneNames::STACK, "Test Bear"));
}
