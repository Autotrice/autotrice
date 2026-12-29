// F1-4: picks that ask nobody ("sacrifice this", "discard your hand", "discard N at random") after an earlier effect.
// The cards are collected when the step runs. Scripts are made-up cards in Forge syntax.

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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

/// Picks the first or the last candidate, as the test says.
class HighestRng : public RNG_Abstract
{
public:
    bool last = true;
    unsigned int rand(int min, int max) override
    {
        return static_cast<unsigned int>(last ? max : min);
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
    {"bomber", "Name:Test Bomber\nManaCost:2 R\nTypes:Creature Human\nPT:2/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigMake | TriggerDescription$ When this enters, make a snake, then sacrifice this.\n"
               "SVar:TrigMake:DB$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | TokenOwner$ You | "
               "SubAbility$ DBSac\n"
               "SVar:DBSac:DB$ Sacrifice | SacValid$ Self\n"},
    {"leaver", "Name:Test Leaver\nManaCost:2 R\nTypes:Creature Human\nPT:2/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigGo | TriggerDescription$ When this enters, return it to hand, then sacrifice it.\n"
               "SVar:TrigGo:DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Hand | "
               "SubAbility$ DBSac\n"
               "SVar:DBSac:DB$ Sacrifice | SacValid$ Self\n"},
    {"bomber2", "Name:Test Bomber Gain\nManaCost:2 R\nTypes:Creature Human\nPT:2/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ TrigMake | TriggerDescription$ When this enters, make a snake, sacrifice this, gain 2.\n"
                "SVar:TrigMake:DB$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | TokenOwner$ You | "
                "SubAbility$ DBSac\n"
                "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | SubAbility$ DBGain\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"mixer", "Name:Test Mixer\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Golem | Hidden$ True | "
              "Mandatory$ True | SubAbility$ DBOpp\n"
              "SVar:DBOpp:DB$ Discard | Defined$ Player.Opponent | Mode$ Random | NumCards$ 1\n"},
    {"gamble", "Name:Test Gamble\nManaCost:R\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Golem | Hidden$ True | "
               "Mandatory$ True | SubAbility$ DBDiscard\n"
               "SVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ Random | NumCards$ 1\n"},
    {"wheel", "Name:Test Wheel\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Golem | Hidden$ True | "
              "Mandatory$ True | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ 2 | SubAbility$ DBHand\n"
              "SVar:DBHand:DB$ Discard | Defined$ You | Mode$ Hand\n"},
    {"chosen", "Name:Test Chosen\nManaCost:R\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Golem | Hidden$ True | "
               "Mandatory$ True | SubAbility$ DBDiscard\n"
               "SVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ TgtChoose | NumCards$ 1\n"},
    {"sweep", "Name:Test Sweep\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Golem | Hidden$ True | "
              "Mandatory$ True | SubAbility$ DBHand\n"
              "SVar:DBHand:DB$ Discard | Mode$ Hand\n"},
    {"cull", "Name:Test Cull\nManaCost:2 R\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Golem | Hidden$ True | "
             "Mandatory$ True | SubAbility$ DBSac\n"
             "SVar:DBSac:DB$ Sacrifice | SacValid$ Creature | SacMessage$ creature | TgtPrompt$ Choose a creature | "
             "Amount$ 1\n"},
    {"peeker", "Name:Test Peeker\nManaCost:2 B\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Golem | Hidden$ True | "
               "Mandatory$ True | SubAbility$ DBPeek\n"
               "SVar:DBPeek:DB$ Discard | Defined$ Player.Opponent | Mode$ RevealYouChoose | NumCards$ 1\n"},
    {"defined", "Name:Test Defined\nManaCost:R\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Golem | Hidden$ True | "
                "Mandatory$ True | SubAbility$ DBDiscard\n"
                "SVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ Defined | DefinedCards$ ValidHand Card\n"},
    {"revealall", "Name:Test Reveal All\nManaCost:R\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Golem | Hidden$ True | "
                  "Mandatory$ True | SubAbility$ DBDiscard\n"
                  "SVar:DBDiscard:DB$ Discard | Defined$ Player.Opponent | Mode$ RevealDiscardAll | "
                  "DiscardValid$ Card.nonLand\n"},
    {"probing", "Name:Test Probing\nManaCost:2 U\nTypes:Sorcery\nK:Kicker:1 B\n"
                "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBMine\n"
                "SVar:DBMine:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBTheirs\n"
                "SVar:DBTheirs:DB$ Discard | Condition$ Kicked | Defined$ Player.Opponent | NumCards$ 1 | "
                "Mode$ RevealYouChoose\n"},
    {"gnawer", "Name:Test Gnawer\nManaCost:2 R\nTypes:Creature Troll\nPT:2/2\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigEat | TriggerDescription$ When this enters, exile a golem from your graveyard. If you "
               "do, put a counter on this. Otherwise sacrifice it.\n"
               "SVar:TrigEat:DB$ ChangeZone | Hidden$ True | Mandatory$ True | ChangeType$ Golem | "
               "Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | SubAbility$ DBCounter\n"
               "SVar:DBCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ConditionDefined$ Remembered | "
               "ConditionPresent$ Card | ConditionCompare$ GE1 | SubAbility$ DBSac\n"
               "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | ConditionDefined$ Remembered | ConditionPresent$ Card | "
               "ConditionCompare$ EQ0 | SubAbility$ DBClean\n"
               "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bomber", "Test Bomber Gain", "Test Mixer", "Test Leaver", "Test Gamble", "Test Wheel", "Test Chosen",
          "Test Sweep", "Test Cull", "Test Peeker", "Test Probing", "Test Gnawer", "Test Defined", "Test Reveal All"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    deck.addCard("Test Golem", "main"); // the one card a fetch can find
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

int snakesOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getTokenScript() == QLatin1String("g_1_1_snake_test") ? 1 : 0;
    }
    return n;
}

int partialNotices(const GameEventStorage &ges)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
            ++n;
        }
    }
    return n;
}

int countNamed(Server_Player *player, const char *zone, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

class UnpromptedAfterTest : public ::testing::Test
{
protected:
    HighestRng testRng;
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
        server.library.addTokenScript(
            "g_1_1_snake_test", "Name:Snake Token\nManaCost:no cost\nTypes:Creature Snake\nPT:1/1\nColors:green\n");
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
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

/// Puts the whole hand back into the library, so the hand is only what the test adds and the one golem is findable.
void clearHand(Server_Player *player)
{
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    while (!hand->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(hand->getCards().first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, hand, {&move}, deck, 0, 0), Response::RespOk);
    }
}

/// The open question's responder picks the options at @p picks.
Response::ResponseCode answer(Server_Game *game, const QList<int> &picks)
{
    const PendingResolve *pending = game->getPendingResolve();
    if (!pending) {
        return Response::RespContextError;
    }
    Command_PromptResponse response;
    response.set_prompt_id(pending->promptId);
    for (int pick : picks) {
        response.add_option(pick);
    }
    auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
    GameEventStorage ges;
    ResponseContainer rc(0);
    const Response::ResponseCode code = responder->cmdPromptResponse(response, rc, ges);
    ges.sendToGame(game);
    return code;
}

/// Casts a spell by hand: on the stack and resolved.
#define CAST(player, name, out)                                                                                        \
    Server_Card *out = put(player, name, ZoneNames::STACK);                                                            \
    ASSERT_NE(out, nullptr);                                                                                           \
    ASSERT_EQ(resolve(player, out), Response::RespOk);

TEST_F(UnpromptedAfterTest, SacrificesSelfAfterToken)
{
    startGame();
    Server_Card *bomber = enter(players[0], "Test Bomber");
    ASSERT_NE(bomber, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(snakesOn(players[0]), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bomber"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bomber"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk); // one undo takes back both steps
    EXPECT_EQ(snakesOn(players[0]), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bomber"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bomber"), 0);
}

TEST_F(UnpromptedAfterTest, RandomDiscardMayHitTheFetchedCard)
{
    startGame();
    clearHand(players[0]);
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    testRng.last = false; // the first card of the hand: the fetch puts the golem there
    CAST(players[0], "Test Gamble", spell)
    if (game->getPendingResolve()) {
        ASSERT_EQ(answer(game, {0}), Response::RespOk); // fetch the golem
    }
    // The generator picks the first card of the hand, the golem the fetch just added.
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
}

TEST_F(UnpromptedAfterTest, DiscardHandCountsDrawnCards)
{
    startGame();
    clearHand(players[0]);
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    CAST(players[0], "Test Wheel", spell)
    if (game->getPendingResolve()) {
        ASSERT_EQ(answer(game, {0}), Response::RespOk); // fetch the golem
    }
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 5); // bear, golem, two drawn, spell
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1);
}

/// An earlier step that moves the source itself is already refused at planning (the source would leave twice), so no
/// supported script reaches the run-time "source is gone" skip with a real resolve; the whole resolve stays manual and
/// changes nothing. (Blinking the source in an earlier step has no supported form either.)
TEST_F(UnpromptedAfterTest, SourceMovedByAnEarlierStepStaysManual)
{
    startGame();
    Server_Card *leaver = enter(players[0], "Test Leaver");
    ASSERT_NE(leaver, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_NE(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Leaver"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Leaver"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Leaver"), 0);
}

/// A step after the late sacrifice: the sacrifice and the later gain share one undo list, in the order they ran.
TEST_F(UnpromptedAfterTest, UndoCoversAStepAfterTheSacrifice)
{
    startGame();
    const int life = players[0]->getLifeTotal();
    Server_Card *bomber = enter(players[0], "Test Bomber Gain");
    ASSERT_NE(bomber, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bomber Gain"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    EXPECT_EQ(snakesOn(players[0]), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bomber Gain"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bomber Gain"), 0);
}

/// Each opponent discards one card at random behind a fetch, and one undo gives both cards back.
TEST_F(UnpromptedAfterTest, EachOpponentDiscardsAtRandom)
{
    startGame();
    for (Server_Player *p : players) {
        clearHand(p);
    }
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    for (int i : {1, 2}) {
        put(players[i], "Test Bear", ZoneNames::HAND);
        put(players[i], "Test Bomber", ZoneNames::HAND);
    }
    CAST(players[0], "Test Mixer", spell)
    if (game->getPendingResolve()) {
        ASSERT_EQ(answer(game, {0}), Response::RespOk);
    }
    for (int i : {1, 2}) {
        EXPECT_EQ(players[i]->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
        EXPECT_EQ(players[i]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1);
    }
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Golem"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i : {1, 2}) {
        EXPECT_EQ(players[i]->getZones().value(ZoneNames::HAND)->getCards().size(), 2);
        EXPECT_EQ(players[i]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 0);
    }
}

/// A chosen discard behind a fetch (F1-6 resolve pause): the fetch runs, the spell waits on the stack, the caster is
/// asked which card to discard (the fetched card included), the pick is discarded, and one undo takes back both steps.
TEST_F(UnpromptedAfterTest, ChosenDiscardAsksAfterTheFetch)
{
    startGame();
    clearHand(players[0]);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Chosen", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    // The fetch has happened and the spell is still on the stack, waiting for the discard.
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Golem"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Chosen"), 1);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    EXPECT_EQ(pending->spec.options.size(), 2) << "the bear and the fetched golem";
    int bearOption = -1;
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].cardId == bear->getId()) {
            bearOption = i;
        }
    }
    ASSERT_GE(bearOption, 0);
    ASSERT_EQ(answer(game, {bearOption}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Golem"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Chosen"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Chosen"), 1);
    // One undo restores everything.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Golem"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Chosen"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Chosen"), 1);
}

/// The server's late pick arm reads the shared Mode$ table: a Discard whose mode is quiet at resolve but not an
/// unprompted pick (Mode$ Defined, Mode$ RevealDiscardAll) is refused after a fetch, not collected against the live
/// hand.
TEST_F(UnpromptedAfterTest, DefinedAndRevealDiscardAllStayManualAfterAFetch)
{
    for (const char *name : {"Test Defined", "Test Reveal All"}) {
        startGame();
        clearHand(players[0]);
        put(players[0], "Test Bear", ZoneNames::HAND);
        put(players[0], "Test Golem", ZoneNames::GRAVE);
        Server_Card *spell = put(players[0], QString::fromLatin1(name), ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        EXPECT_NE(resolve(players[0], spell), Response::RespOk) << name;
        EXPECT_EQ(game->getPendingResolve(), nullptr) << name;
        EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, name), 1) << name;
        EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), 1) << name;
        EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Golem"), 0) << name;
        EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), 1) << name;
        delete game;
        game = nullptr;
    }
}

/// P1b: a Discard with no Defined$ is the controller's, so it needs no pick: "discard your hand" after a fetch
/// discards the fetched card too, and one undo takes both steps back.
TEST_F(UnpromptedAfterTest, DiscardWithoutDefinedMeansTheControllerAfterTheFetch)
{
    startGame();
    clearHand(players[0]);
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    CAST(players[0], "Test Sweep", spell)
    if (game->getPendingResolve()) {
        ASSERT_EQ(answer(game, {0}), Response::RespOk); // fetch the golem
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), 1) << "fetched, then discarded again";
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Bear"), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), 1);
}

/// P1b: SacMessage$ and TgtPrompt$ only word the question, so a chosen sacrifice behind a fetch is still asked.
TEST_F(UnpromptedAfterTest, SacrificeWithQuestionWordingAsksAfterTheFetch)
{
    startGame();
    clearHand(players[0]);
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Cull", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Golem"), 1) << "the fetch has run";
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.options.size(), 2);
    int firstOption = -1;
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options[i].cardId == first->getId()) {
            firstOption = i;
        }
    }
    ASSERT_GE(firstOption, 0);
    ASSERT_EQ(answer(game, {firstOption}), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Golem"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Cull"), 1);
}

/// P1b: "that player reveals their hand, you choose a card, they discard it" behind a fetch: the caster is asked once
/// per opponent, from that opponent's hand, and one undo gives back the fetch and both discards.
TEST_F(UnpromptedAfterTest, RevealYouChooseAsksTheCasterAfterTheFetch)
{
    startGame();
    for (Server_Player *p : players) {
        clearHand(p);
    }
    put(players[0], "Test Golem", ZoneNames::GRAVE);
    for (int i : {1, 2}) {
        put(players[i], "Test Bear", ZoneNames::HAND);
        put(players[i], "Test Bomber", ZoneNames::HAND);
    }
    Server_Card *spell = put(players[0], "Test Peeker", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Golem"), 1) << "the fetch has run";
    for (int asked = 0; asked < 2; ++asked) {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr) << asked;
        EXPECT_EQ(pending->responderId, players[0]->getPlayerId()) << "the caster picks, not the hand's owner";
        EXPECT_EQ(pending->spec.options.size(), 2);
        ASSERT_EQ(answer(game, {0}), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (int i : {1, 2}) {
        EXPECT_EQ(players[i]->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
        EXPECT_EQ(players[i]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1);
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    for (int i : {1, 2}) {
        EXPECT_EQ(players[i]->getZones().value(ZoneNames::HAND)->getCards().size(), 2);
    }
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::STACK, "Test Peeker"), 1);
}

/// P1b: a `Condition$ Kicked` pick behind another pick: unkicked it never asks, kicked it asks after the first pick.
TEST_F(UnpromptedAfterTest, KickedDiscardAsksOnlyWhenKicked)
{
    for (int kicks : {0, 1}) {
        startGame();
        for (Server_Player *p : players) {
            clearHand(p);
        }
        put(players[0], "Test Bear", ZoneNames::HAND);
        for (int i : {1, 2}) {
            put(players[i], "Test Bear", ZoneNames::HAND);
            put(players[i], "Test Bomber", ZoneNames::HAND);
        }
        Server_Card *spell = put(players[0], "Test Probing", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        spell->setKickerPaid(kicks, false);
        ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the first pick: the bear or the drawn card";
        ASSERT_EQ(answer(game, {0}), Response::RespOk);
        if (kicks == 0) {
            EXPECT_EQ(game->getPendingResolve(), nullptr);
            EXPECT_EQ(players[1]->getZones().value(ZoneNames::HAND)->getCards().size(), 2);
        } else {
            for (int asked = 0; asked < 2; ++asked) {
                ASSERT_NE(game->getPendingResolve(), nullptr) << asked;
                ASSERT_EQ(answer(game, {0}), Response::RespOk);
            }
            EXPECT_EQ(game->getPendingResolve(), nullptr);
            EXPECT_EQ(players[1]->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
            EXPECT_EQ(players[2]->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
        }
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(players[1]->getZones().value(ZoneNames::HAND)->getCards().size(), 2);
        EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), 1);
        delete game;
        game = nullptr;
    }
}

/// P1b: "exile a golem; if you do, a counter; otherwise sacrifice this": the Remembered gates are read as the links are
/// reached. With a golem the permanent grows and stays, without one it is sacrificed; undo restores either.
TEST_F(UnpromptedAfterTest, RememberedGatedSelfSacrificeFollowsTheMove)
{
    for (bool golem : {true, false}) {
        startGame();
        clearHand(players[0]);
        if (golem) {
            put(players[0], "Test Golem", ZoneNames::GRAVE);
        }
        Server_Card *gnawer = enter(players[0], "Test Gnawer");
        ASSERT_NE(gnawer, nullptr);
        Server_Card *offer = offerOn(players[0]);
        ASSERT_NE(offer, nullptr);
        ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
        if (game->getPendingResolve()) {
            ASSERT_EQ(answer(game, {0}), Response::RespOk);
        }
        EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Gnawer"), golem ? 1 : 0);
        EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Gnawer"), golem ? 0 : 1);
        EXPECT_EQ(countNamed(players[0], ZoneNames::EXILE, "Test Golem"), golem ? 1 : 0);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Gnawer"), 1);
        EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Golem"), golem ? 1 : 0);
        delete game;
        game = nullptr;
    }
}

} // namespace
