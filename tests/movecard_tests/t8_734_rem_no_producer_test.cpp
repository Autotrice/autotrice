/** @file t8_734_rem_no_producer_test.cpp
 *  @brief A permanent whose ETBReplacement the server does not run keeps no memory: the graveyard card its
 *         `K:ETBReplacement` SVar would exile stays where it is, so nothing later reads a producer that never ran.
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
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // Living Lore's shape: the ETB replacement exiles an instant from the graveyard and remembers it. The server runs
    // no such replacement, so the permanent enters with nothing exiled and nothing remembered.
    {"lore",
     "Name:Test Lore\nManaCost:3 U\nTypes:Creature Avatar\nPT:1/1\nK:ETBReplacement:Copy:ChooseSpell\n"
     "SVar:ChooseSpell:DB$ ChangeZone | ChangeType$ Instant.YouOwn | ChangeNum$ 1 | Hidden$ True | "
     "Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | Mandatory$ True\n"
     "T:Mode$ DamageDealtOnce | CombatDamage$ True | ValidSource$ Card.Self | Execute$ TrigSacLore | "
     "TriggerZones$ Battlefield\n"
     "SVar:TrigSacLore:AB$ Play | Cost$ Sac<1/CARDNAME> | Defined$ Remembered | Amount$ All | Controller$ You | "
     "WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | ForgetRemembered$ True\n"},
    // The two cards as Forge ships them (cardsfolder/s/sin_prodder.txt and sycorax_commander.txt).
    {"sin_prodder",
     "Name:Sin Prodder\nManaCost:2 R\nTypes:Creature Devil\nPT:3/2\nK:Menace\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPeek | "
     "TriggerDescription$ At the beginning of your upkeep, reveal the top card of your library. Any opponent may have "
     "you put that card into your graveyard. If a player does, CARDNAME deals damage to that player equal to that "
     "card's mana value. Otherwise, put that card into your hand.\n"
     "SVar:TrigPeek:DB$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | ImprintRevealed$ True | "
     "SubAbility$ DBProd\n"
     "SVar:DBProd:DB$ GenericChoice | Defined$ Opponent | TempRemember$ Chooser | Choices$ DBGraveAndDamage,DoNothing "
     "| "
     "ChoicePrompt$ Have them put the card into their graveyard? | ConditionDefined$ Imprinted | "
     "ConditionPresent$ Card | ConditionCompare$ EQ1 | AILogic$ SinProdder | SubAbility$ DBPutIntoHand\n"
     "SVar:DoNothing:DB$ Cleanup | SpellDescription$ No\n"
     "SVar:DBGraveAndDamage:DB$ ChangeZone | Origin$ Library | Destination$ Graveyard | Defined$ Imprinted | "
     "SubAbility$ DBDamage | SpellDescription$ Yes (take damage)\n"
     "SVar:DBDamage:DB$ DealDamage | Defined$ Remembered | NumDmg$ X | SubAbility$ DBCleanup\n"
     "SVar:X:Imprinted$CardManaCost\n"
     "SVar:DBPutIntoHand:DB$ Dig | DigNum$ 1 | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ Hand | "
     "SubAbility$ DBCleanup | ConditionDefined$ Imprinted | ConditionPresent$ Card | ConditionCompare$ EQ1\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"},
    {"sycorax_commander",
     "Name:Sycorax Commander\nManaCost:2 B R\nTypes:Creature Alien Soldier\nPT:4/2\nK:First Strike\nK:Haste\n"
     "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ TrigChoice | "
     "TriggerDescription$ When CARDNAME enters, each opponent faces a villainous choice.\n"
     "SVar:TrigChoice:DB$ VillainousChoice | Defined$ Opponent | Choices$ DBDiscard,DBDamage\n"
     "SVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True | "
     "SubAbility$ DBDraw | SpellDescription$ Opponent discards their hand, then draws that many cards minus one.\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ X | Defined$ Player.IsRemembered | SubAbility$ CleanDrawn\n"
     "SVar:CleanDrawn:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Remembered$Amount/Minus.1\n"
     "SVar:DBDamage:DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ Y | SpellDescription$ CARDNAME deals "
     "damage to opponent equal to the number of cards in their hand.\n"
     "SVar:Y:Count$ValidHand Card.OwnedBy Player.IsRemembered\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Lore", "Test Bolt", "Sin Prodder", "Sycorax Commander"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class RemNoProducerTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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

    int playerCount = 2;

    void startGame()
    {
        const bool commander = false;
        const bool automate = true;
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    /// Moves the first card called @p name out of the library into @p to (the hand, the battlefield, ...).
    static Server_Card *fromLibrary(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
                return zone(player, to)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts a bear on top of @p player's library, so the card Sin Prodder reveals is known and has a mana value.
    static Server_Card *bearOnTop(Server_Player *player)
    {
        Server_Card *bear = fromLibrary(player, "Test Bear", ZoneNames::HAND);
        if (!bear) {
            return nullptr;
        }
        CardToMove move;
        move.set_card_id(bear->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
        return zone(player, ZoneNames::DECK)->getCards().first();
    }

    /// Gives @p player @p count cards in hand, drawn from the top of the library.
    static void fillHand(Server_Player *player, int count)
    {
        for (int i = 0; i < count; ++i) {
            Server_CardZone *deck = zone(player, ZoneNames::DECK);
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, zone(player, ZoneNames::HAND), 0, 0), Response::RespOk);
        }
    }

    /// Casts Sycorax Commander from player 0's library onto the stack and lets it enter the battlefield, which offers
    /// its enters trigger.
    bool enterCommander()
    {
        Server_Card *spell = fromLibrary(players[0], "Sycorax Commander", ZoneNames::STACK);
        if (!spell) {
            return false;
        }
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(players[0]->getPlayerId());
        move->set_start_zone(ZoneNames::STACK);
        move->set_target_player_id(players[0]->getPlayerId());
        move->set_target_zone(ZoneNames::TABLE);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code == Response::RespOk;
    }

    /// Begins player 0's upkeep and resolves the trigger Sin Prodder offers. Returns the resolve command's response.
    Response::ResponseCode startProdderUpkeep(GameEventStorage &ges)
    {
        game->setActivePlayer(0);
        game->setActivePhase(1); // upkeep
        Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
        EXPECT_EQ(stack->getCards().size(), 1);
        if (stack->getCards().isEmpty()) {
            return Response::RespNothing;
        }
        return resolve(players[0], stack->getCards().last(), ges);
    }

    /// Answers the open prompt as @p player with option @p index; the events of the answer land in @p ges.
    void answerOpen(Server_Player *player, unsigned index, GameEventStorage &ges)
    {
        EXPECT_NE(game->getPendingResolve(), nullptr);
        if (game->getPendingResolve()) {
            EXPECT_EQ(game->getPendingResolve()->responderId, player->getPlayerId());
            EXPECT_EQ(answer(player, game->getPendingResolve()->promptId, {index}, ges), Response::RespOk);
        }
    }

    /// Answers the peek prompt Sin Prodder's controller gets before the reveal (nothing to pick).
    void acknowledgeLook(GameEventStorage &ges)
    {
        EXPECT_NE(game->getPendingResolve(), nullptr);
        if (game->getPendingResolve()) {
            EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
            EXPECT_EQ(answer(players[0], game->getPendingResolve()->promptId, {}, ges), Response::RespOk);
        }
    }

    /// Whether @p ges carries the library-look notice the peek-and-reveal step writes when it executes.
    static bool lookNotice(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::LIBRARY_LOOKED) {
                return true;
            }
        }
        return false;
    }
};

#define PUT(var, name, p, to)                                                                                          \
    Server_Card *var = put(p, name, to);                                                                               \
    ASSERT_NE(var, nullptr)

static int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

TEST_F(RemNoProducerTest, TheUnrunEtbReplacementExilesNothingFromTheGraveyard)
{
    startGame();
    PUT(bolt, "Test Bolt", players[0], ZoneNames::GRAVE);
    (void)bolt;
    PUT(lore, "Test Lore", players[0], ZoneNames::TABLE);
    (void)lore;
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bolt"), 1) << "no ETB replacement ran";
    EXPECT_EQ(inZone(players[0], ZoneNames::EXILE, "Test Bolt"), 0);
    EXPECT_EQ(inZone(players[0], ZoneNames::TABLE, "Test Lore"), 1) << "the permanent still entered";
}

/// The cards the tests read the mana value of: Sin Prodder deals damage equal to the revealed card's.
static int manaValueOf(const QString &name)
{
    return name == QLatin1String("Test Bear") ? 2 : name == QLatin1String("Test Bolt") ? 1 : 0;
}

TEST_F(RemNoProducerTest, SinProdderRevealsTheTopCardBeforeAnyOpponentIsAsked)
{
    startGame();
    Server_Card *prodder = fromLibrary(players[0], "Sin Prodder", ZoneNames::TABLE);
    ASSERT_NE(prodder, nullptr);
    Server_Card *top = bearOnTop(players[0]);
    ASSERT_NE(top, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(startProdderUpkeep(resolved), Response::RespOk);
    // The controller looks first; nobody else has been asked anything yet.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    EXPECT_TRUE(prodder->getImprintedCards().isEmpty()) << "nothing revealed before the controller looked";
    GameEventStorage looked;
    acknowledgeLook(looked);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(prodder->getImprintedCards().size(), 1) << "the reveal already ran: the card is imprinted";
    if (!prodder->getImprintedCards().isEmpty()) {
        EXPECT_EQ(prodder->getImprintedCards().first(), top);
    }
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RemNoProducerTest, SinProdderDamagesTheOpponentWhoPutsTheCardInTheGraveyard)
{
    startGame();
    Server_Card *prodder = fromLibrary(players[0], "Sin Prodder", ZoneNames::TABLE);
    ASSERT_NE(prodder, nullptr);
    Server_Card *top = bearOnTop(players[0]);
    ASSERT_NE(top, nullptr);
    const int handBefore = handSize(players[0]);
    GameEventStorage resolved;
    ASSERT_EQ(startProdderUpkeep(resolved), Response::RespOk);
    {
        GameEventStorage g;
        acknowledgeLook(g);
    }
    {
        GameEventStorage g;
        answerOpen(players[1], 0, g);
    } // "yes": put it into the graveyard
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - manaValueOf("Test Bear")) << "damage equals the card's mana value";
    EXPECT_EQ(handSize(players[0]), handBefore) << "a card put into the graveyard is not also put into the hand";
}

TEST_F(RemNoProducerTest, SinProdderPutsTheCardIntoTheHandWhenTheOpponentDeclines)
{
    startGame();
    ASSERT_NE(fromLibrary(players[0], "Sin Prodder", ZoneNames::TABLE), nullptr);
    Server_Card *top = bearOnTop(players[0]);
    ASSERT_NE(top, nullptr);
    const int handBefore = handSize(players[0]);
    GameEventStorage resolved;
    ASSERT_EQ(startProdderUpkeep(resolved), Response::RespOk);
    {
        GameEventStorage g;
        acknowledgeLook(g);
    }
    {
        GameEventStorage g;
        answerOpen(players[1], 1, g);
    } // "no"
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), handBefore + 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RemNoProducerTest, SinProdderAsksNobodyWhenThereIsNoCardToReveal)
{
    startGame();
    ASSERT_NE(fromLibrary(players[0], "Sin Prodder", ZoneNames::TABLE), nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    while (!deck->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, deck, {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0), Response::RespOk);
    }
    const int handBefore = handSize(players[0]);
    GameEventStorage resolved;
    ASSERT_EQ(startProdderUpkeep(resolved), Response::RespOk);
    // ConditionDefined$ Imprinted: with nothing imprinted the choice is not asked and nothing is put into the hand.
    if (game->getPendingResolve()) {
        EXPECT_NE(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    }
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[0]), handBefore);
}

TEST_F(RemNoProducerTest, SinProdderStopsAskingOpponentsOnceOneHasTakenTheCard)
{
    playerCount = 3;
    startGame();
    ASSERT_NE(fromLibrary(players[0], "Sin Prodder", ZoneNames::TABLE), nullptr);
    Server_Card *top = bearOnTop(players[0]);
    ASSERT_NE(top, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(startProdderUpkeep(resolved), Response::RespOk);
    {
        GameEventStorage g;
        acknowledgeLook(g);
    }
    {
        GameEventStorage g;
        answerOpen(players[1], 0, g);
    } // the first opponent puts it into the graveyard
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the other opponent is not asked about a card that is gone";
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - manaValueOf("Test Bear"));
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(RemNoProducerTest, SinProdderAsksTheNextOpponentWhenTheFirstDeclines)
{
    playerCount = 3;
    startGame();
    ASSERT_NE(fromLibrary(players[0], "Sin Prodder", ZoneNames::TABLE), nullptr);
    Server_Card *top = bearOnTop(players[0]);
    ASSERT_NE(top, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(startProdderUpkeep(resolved), Response::RespOk);
    {
        GameEventStorage g;
        acknowledgeLook(g);
    }
    {
        GameEventStorage g;
        answerOpen(players[1], 1, g);
    } // the first opponent declines
    ASSERT_NE(game->getPendingResolve(), nullptr);
    {
        GameEventStorage g;
        answerOpen(players[2], 0, g);
    } // the second takes it
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40 - manaValueOf("Test Bear"));
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(RemNoProducerTest, SycoraxCommanderOpponentDiscardsTheirHandAndDrawsOneFewer)
{
    startGame();
    fillHand(players[1], 5);
    const int hand = handSize(players[1]);
    ASSERT_TRUE(enterCommander());
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack->getCards().last(), ges), Response::RespOk);
    {
        GameEventStorage g;
        answerOpen(players[1], 0, g);
    }
    EXPECT_EQ(handSize(players[1]), hand - 1) << "discarded the hand, drew that many minus one";
}

TEST_F(RemNoProducerTest, SycoraxCommanderRefusesTheDamageChoiceRatherThanCountTheWrongHand)
{
    startGame();
    fillHand(players[1], 5);
    fillHand(players[0], 2); // the two hands differ, so counting the wrong hand would show
    const int hand = handSize(players[1]);
    ASSERT_TRUE(enterCommander());
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack->getCards().last(), ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answered;
    // The server does not read `Count$ValidHand Card.OwnedBy Player.IsRemembered` yet: it leaves the damage to the
    // players instead of guessing a hand, so nobody loses life or cards.
    EXPECT_NE(answer(players[1], game->getPendingResolve()->promptId, {1}, answered), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[1]), hand);
}

TEST_F(RemNoProducerTest, SycoraxCommanderDrawsNothingWhenTheOpponentHadNoCards)
{
    startGame();
    Server_CardZone *hand = zone(players[1], ZoneNames::HAND);
    while (!hand->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(hand->getCards().first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->moveCard(ges, hand, {&move}, zone(players[1], ZoneNames::GRAVE), 0, 0), Response::RespOk);
    }
    ASSERT_TRUE(enterCommander());
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], stack->getCards().last(), ges), Response::RespOk);
    {
        GameEventStorage g;
        answerOpen(players[1], 0, g);
    }
    EXPECT_EQ(handSize(players[1]), 0) << "no cards discarded: minus one is no draw at all";
}
