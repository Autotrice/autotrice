/** @file forget_played_test.cpp
 *  @brief FORGET-PLAYED: `Play | ForgetPlayed$ True` takes the cast card out of Remembered, so later
 *         ConditionDefined$ Remembered links skip it; a declined card stays remembered. The chain is Commander
 *         Spock's, on a made-up sorcery.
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
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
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

namespace
{

// The global `RNG_Abstract *rng` comes from movecard_rng.cpp (this test is in the grouped suite).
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

// Commander Spock's SVars; X is the number of differently named lands the caster controls.
const char *kScripts[][2] = {
    {"chain",
     "Name:Test Reveal Chain\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | RememberRevealed$ True | SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell.cmcLEX | ForgetPlayed$ True | "
     "WithoutManaCost$ True | Optional$ True | SubAbility$ DBChangeZone\n"
     "SVar:DBChangeZone:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Battlefield | "
     "Optional$ True | Tapped$ True | ForgetChanged$ True | ConditionDefined$ Remembered | ConditionPresent$ Land | "
     "SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | ConditionDefined$ Remembered | ConditionPresent$ Card | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Count$Valid Land.YouCtrl$DifferentCardNames\n"},
    // CHANGEZONE-SHUFFLE: the same remembered library move to the hand, with and without `Shuffle$ True`.
    {"shuffle",
     "Name:Test Shuffle Chain\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | RememberRevealed$ True | SubAbility$ DBMove\n"
     "SVar:DBMove:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | Shuffle$ True | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"noshuffle",
     "Name:Test NoShuffle Chain\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | RememberRevealed$ True | SubAbility$ DBMove\n"
     "SVar:DBMove:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand | Shuffle$ False | "
     "SubAbility$ DBShuf\n"
     "SVar:DBShuf:DB$ Shuffle | Defined$ You | SubAbility$ DBCleanup\n"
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
    for (const char *name :
         {"Test Reveal Chain", "Test Shuffle Chain", "Test NoShuffle Chain", "Test Bear", "Island"}) {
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

int shuffleEventsOf(const GameEventStorage &ges)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        n += item->getGameEvent().HasExtension(Event_Shuffle::ext) ? 1 : 0;
    }
    return n;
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

class ForgetPlayedTest : public ::testing::Test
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
    Server_Card *setUpChain(const QString &top, const QString &chainName = QStringLiteral("Test Reveal Chain"))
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
        Server_Card *chain = moveFromDeck(me, chainName, ZoneNames::STACK);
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
        shuffles = 0;
        auto ges = std::make_unique<GameEventStorage>();
        ASSERT_EQ(resolveCard(players[0], chain, *ges), Response::RespOk);
        for (unsigned answer : answers) {
            shuffles += shuffleEventsOf(*ges);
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
        shuffles += shuffleEventsOf(*ges);
        EXPECT_FALSE(promptRequestOf(*ges).has_prompt());
    }

    int shuffles = 0; ///< Event_Shuffle count seen by the last resolveAnswering

    int handSize() const
    {
        return int(players[0]->getZones().value(ZoneNames::HAND)->getCards().size());
    }
};

TEST(ForgetPlayedSupport, CommanderSpockIsSupported)
{
    if (cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const rules::CardScript script = rules::CardScript::parse(readScript("c/commander_spock.txt"));
    ASSERT_FALSE(script.faces.isEmpty());
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    EXPECT_FALSE(support.vetoed);
    for (const rules::AbilitySupport &a : support.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(QLatin1Char(',')).toStdString();
    }
}

TEST_F(ForgetPlayedTest, CastCardIsForgottenSoNothingIsDrawnAndUndoes)
{
    startGame(true);
    Server_Card *chain = setUpChain("Test Bear");
    resolveAnswering(chain, {0, 0}); // the look, then "cast it"
    EXPECT_TRUE(inZone(players[0], ZoneNames::STACK, "Test Bear"));
    EXPECT_EQ(handSize(), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_FALSE(inZone(players[0], ZoneNames::STACK, "Test Bear"));
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), "Test Bear");
}

TEST_F(ForgetPlayedTest, DeclinedCardStaysRememberedAndIsDrawn)
{
    startGame(true);
    Server_Card *chain = setUpChain("Test Bear");
    resolveAnswering(chain, {0, 1}); // the look, then "don't cast"
    EXPECT_FALSE(inZone(players[0], ZoneNames::STACK, "Test Bear"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
    EXPECT_EQ(handSize(), 1);
}

TEST_F(ForgetPlayedTest, RevealedLandGoesToBattlefieldAndNothingIsDrawn)
{
    startGame(true);
    Server_Card *chain = setUpChain("Forest");
    const int lands = int(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size());
    resolveAnswering(chain, {0, 0});
    EXPECT_EQ(int(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size()), lands + 1);
    EXPECT_EQ(handSize(), 0);
}

TEST_F(ForgetPlayedTest, RememberedLibraryMoveShufflesWhenShuffleIsTrue)
{
    startGame(true);
    Server_Card *chain = setUpChain("Test Bear", "Test Shuffle Chain");
    resolveAnswering(chain, {0}); // the look
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
    EXPECT_EQ(shuffles, 1);
}

TEST_F(ForgetPlayedTest, RememberedLibraryMoveWithShuffleFalseOnlyShufflesViaTheLaterLink)
{
    startGame(true);
    Server_Card *chain = setUpChain("Test Bear", "Test NoShuffle Chain");
    resolveAnswering(chain, {0});
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
    EXPECT_EQ(shuffles, 1); // the move itself doesn't shuffle; the DB$ Shuffle link does, once
}

} // namespace
