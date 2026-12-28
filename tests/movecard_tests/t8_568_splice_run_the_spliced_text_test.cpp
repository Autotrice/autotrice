/** @file t8_568_splice_run_the_spliced_text_test.cpp
 *  @brief SPLICE (CR 702.46c): the text of each card spliced onto a spell runs as part of that spell's chain,
 *         after the spell's own effect, with its SVars kept apart from the host's and from another spliced
 *         card's (two cards' DBDraw never overwrite each other), and a spliced effect with a target needs its
 *         own arrow. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/resolve_pause.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    // A host with its own targeted effect, so the spliced effect runs after a link that already took a target.
    {"pump_host", "Name:Test Pump Host\nManaCost:1 U\nTypes:Instant Arcane\n"
                  "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1 | SpellDescription$ Target creature "
                  "gets +1/+1 until end of turn.\n"},
    // Kodama's Might shape: splice onto Arcane for {G}, +2/+2.
    {"might", "Name:Test Might\nManaCost:G\nTypes:Instant Arcane\nK:Splice:Arcane:G\n"
              "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +2 | SpellDescription$ Target creature gets "
              "+2/+2 until end of turn.\n"},
    // A host whose own chain uses SVar DBDraw.
    {"draw_host", "Name:Test Draw Host\nManaCost:1 U\nTypes:Instant Arcane\n"
                  "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBDraw | SpellDescription$ Draw a card.\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    // A splice whose chain uses the same SVar name, DBDraw, but draws three.
    {"draw_splice", "Name:Test Draw Splice\nManaCost:G\nTypes:Instant Arcane\nK:Splice:Arcane:G\n"
                    "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBDraw | SpellDescription$ Draw a card.\n"
                    "SVar:DBDraw:DB$ Draw | NumCards$ 3\n"},
    // A host that reads its own X.
    {"x_host", "Name:Test X Host\nManaCost:1 U\nTypes:Instant Arcane\n"
               "A:SP$ Draw | NumCards$ X | SpellDescription$ Draw X cards.\nSVar:X:Number$1\n"},
    // Two splices that both read an X of their own, with different values.
    {"x_one", "Name:Test X One\nManaCost:G\nTypes:Instant Arcane\nK:Splice:Arcane:G\n"
              "A:SP$ Draw | NumCards$ X | SpellDescription$ Draw X cards.\nSVar:X:Number$1\n"},
    {"x_three", "Name:Test X Three\nManaCost:G\nTypes:Instant Arcane\nK:Splice:Arcane:G\n"
                "A:SP$ Draw | NumCards$ X | SpellDescription$ Draw X cards.\nSVar:X:Number$3\n"},
    // A splice with a target of its own.
    {"target_splice", "Name:Test Target Splice\nManaCost:G\nTypes:Instant Arcane\nK:Splice:Arcane:G\n"
                      "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | SpellDescription$ CARDNAME deals 2 damage to "
                      "any target.\n"},
    // A host with no target of its own.
    {"plain_arcane", "Name:Test Plain Arcane\nManaCost:U\nTypes:Instant Arcane\n"
                     "A:SP$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"},
    // A host whose discard link (after a draw) asks for a pick, so the resolve pauses in the middle of the chain.
    // Its X forces a spliced card's X to be renamed.
    {"pause_host", "Name:Test Pause Host\nManaCost:1 U\nTypes:Instant Arcane\n"
                   "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBDiscard | SpellDescription$ Draw a card, then discard a "
                   "card.\nSVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n"
                   "SVar:X:Number$1\n"},
    // Minamo's Meddling.
    {"meddling", "Name:Test Meddling\nManaCost:2 U U\nTypes:Instant\n"
                 "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | SubAbility$ DBDisCard | "
                 "RememberSplicedOntoCounteredSpell$ True\n"
                 "SVar:DBDisCard:DB$ Discard | Defined$ TargetedController | "
                 "DiscardValid$ Card.sharesNameWith Remembered | Mode$ RevealDiscardAll | SubAbility$ DBCleanup\n"
                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Pump Host", "Test Might", "Test Draw Host", "Test Draw Splice", "Test X Host", "Test X One",
          "Test X Three", "Test Target Splice", "Test Plain Arcane", "Test Pause Host", "Test Meddling", "Test Bear"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
        deck.addCard("Forest", "main");
        deck.addCard("Mountain", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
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

QString refusalOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const auto &n = event.GetExtension(Event_GameLogNotice::ext);
            if (n.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(n.reason());
            }
        }
    }
    return {};
}

class SpliceTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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
                          .automateCardEffects = true};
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
        game->setActivePhase(3); // first main phase so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *inHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Moves @p card to @p to and returns it there.
    static Server_Card *moveTo(Server_Player *player, Server_Card *card, const char *to)
    {
        const QList<Server_Card *> before = zone(player, to)->getCards();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, card->getZone(), {&move}, zone(player, to), 0, 0), Response::RespOk);
        for (Server_Card *moved : zone(player, to)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand (or moves one there from the library) to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        Server_Card *card = inHand(player, name);
        if (!card) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !card; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove move;
                    move.set_card_id(i); // the library addresses cards by position
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            card = moved;
                        }
                    }
                }
            }
        }
        if (!card) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        if (qstrcmp(card->getZone()->getName().toStdString().c_str(), to) == 0) {
            return card;
        }
        return moveTo(player, card, to);
    }

    Server_Card *castFromHand(Server_Player *player, const QString &name, GameEventStorage &ges)
    {
        Server_Card *card = inHand(player, name);
        if (!card) {
            card = put(player, name, ZoneNames::HAND);
        }
        EXPECT_NE(card, nullptr);
        if (!card) {
            return nullptr;
        }
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> before = stack->getCards();
        CardToMove move;
        move.set_card_id(card->getId());
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, stack, stack->getCards().size(), 0),
                  Response::RespOk);
        game->openCastChoices(ges);
        for (Server_Card *c : stack->getCards()) {
            if (!before.contains(c)) {
                return c;
            }
        }
        ADD_FAILURE() << "cast card not on stack";
        return nullptr;
    }

    static Response::ResponseCode
    answer(Server_Player *player, uint32_t promptId, const QList<unsigned> &options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned opt : options) {
            cmd.add_option(opt);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        ResponseContainer rc(0);
        Paid out;
        out.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            out.response = *re;
            out.hasResponse = true;
        }
        return out;
    }

    static void arrowToCard(Server_Player *player, const Server_Card *from, const Server_Card *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(to->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(to->getZone()->getName().toStdString());
        cmd.set_target_card_id(to->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static void setPool(Server_Player *player, int w, int u, int b, int r, int g)
    {
        const QMap<QString, int> values{{"w", w}, {"u", u}, {"b", b}, {"r", r}, {"g", g}, {"x", 0}};
        for (Server_Counter *cnt : player->getCounters()) {
            if (values.contains(cnt->getName())) {
                cnt->setCount(values.value(cnt->getName()));
            }
        }
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static int countIn(Server_Player *player, const char *where, const QString &name)
    {
        int found = 0;
        for (const Server_Card *card : zone(player, where)->getCards()) {
            found += card->getName() == name ? 1 : 0;
        }
        return found;
    }

    /// Player 0 casts Test Plain Arcane and splices Test Might onto it (or declines), then player 1 aims Test Meddling
    /// at it.
    void castAndMeddle(bool splice, Server_Card *&spell, Server_Card *&meddling)
    {
        ASSERT_NE(put(players[0], "Test Might", ZoneNames::HAND), nullptr);
        GameEventStorage castGes;
        spell = castFromHand(players[0], "Test Plain Arcane", castGes);
        ASSERT_NE(spell, nullptr);
        const Event_PromptRequest offer = requestOf(castGes);
        ASSERT_GT(offer.prompt().options_size(), 0);
        int might = -1;
        for (int i = 0; i < offer.prompt().options_size(); ++i) {
            if (offer.prompt().options(i).card().name() == "Test Might") {
                might = i;
            }
        }
        ASSERT_GE(might, 0);
        GameEventStorage ansGes;
        ASSERT_EQ(answer(players[0], offer.prompt().prompt_id(),
                         splice ? QList<unsigned>{unsigned(might)} : QList<unsigned>{}, ansGes),
                  Response::RespOk);
        ASSERT_EQ(spell->getSplicedCardIds().size(), splice ? 1 : 0);
        meddling = put(players[1], "Test Meddling", ZoneNames::STACK);
        ASSERT_NE(meddling, nullptr);
        arrowToCard(players[1], meddling, spell);
    }

    static int deckSize(Server_Player *player)
    {
        return int(zone(player, ZoneNames::DECK)->getCards().size());
    }

    static Response::ResponseCode undo(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    /// Answers the open paused-resolve prompt with option @p index.
    static Response::ResponseCode answerPending(Server_Game *game, Server_Player *player, int index)
    {
        const PendingResolve *prompt = game ? game->getPendingResolve() : nullptr;
        if (!prompt) {
            return Response::RespContextError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        cmd.add_option(unsigned(index));
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }
};

// Minamo's Meddling: the spell's controller discards each card with the same name as a card spliced onto it.
TEST_F(SpliceTest, MeddlingDiscardsEveryCardNamedLikeASplicedOne)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = nullptr;
    Server_Card *meddling = nullptr;
    castAndMeddle(true, spell, meddling);
    ASSERT_NE(meddling, nullptr);
    const int mights = countIn(p, ZoneNames::HAND, "Test Might");
    const int others = int(zone(p, ZoneNames::HAND)->getCards().size()) - mights;
    ASSERT_GE(mights, 1);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], meddling, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(p, ZoneNames::STACK, "Test Plain Arcane"), 0) << "countered";
    EXPECT_EQ(countIn(p, ZoneNames::HAND, "Test Might"), 0);
    EXPECT_EQ(countIn(p, ZoneNames::GRAVE, "Test Might"), mights);
    EXPECT_EQ(int(zone(p, ZoneNames::HAND)->getCards().size()), others) << "no other card is discarded";
}

TEST_F(SpliceTest, MeddlingDiscardsNothingWithoutASplice)
{
    startGame();
    Server_Card *spell = nullptr;
    Server_Card *meddling = nullptr;
    castAndMeddle(false, spell, meddling);
    ASSERT_NE(meddling, nullptr);
    const auto hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], meddling, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, "Test Plain Arcane"), 0) << "countered";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(SpliceTest, MeddlingIsLeftToThePlayersWhenASplicedCardHasLeftTheHand)
{
    startGame();
    Server_Card *spell = nullptr;
    Server_Card *meddling = nullptr;
    castAndMeddle(true, spell, meddling);
    ASSERT_NE(meddling, nullptr);
    Server_Card *spliced = zone(players[0], ZoneNames::HAND)->getCard(spell->getSplicedCardIds().first());
    ASSERT_NE(spliced, nullptr);
    ASSERT_NE(moveTo(players[0], spliced, ZoneNames::GRAVE), nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[1], meddling, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains("has left the hand")) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, "Test Plain Arcane"), 1) << "nothing changed";
}

TEST_F(SpliceTest, KodamasMightSplicedPumpsTheTargetAfterTheHostsOwnEffect)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Might", ZoneNames::HAND), nullptr);
    Server_Card *first = put(p, "Test Bear");
    Server_Card *second = put(p, "Test Bear");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Pump Host", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 2, 0, 0, 1); // {1}{U} for the host, {G} for the might
    GameEventStorage payGes;
    ASSERT_TRUE(pay(p, spell, payGes).response.paid());
    arrowToCard(p, spell, first);  // the host's +1/+1
    arrowToCard(p, spell, second); // the might's +2/+2

    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    const rules::CardFacts firstFacts = serverrules::factsOf(server.library, first, true);
    const rules::CardFacts secondFacts = serverrules::factsOf(server.library, second, true);
    EXPECT_EQ(firstFacts.power, 3); // 2/2 then the host's +1/+1
    EXPECT_EQ(firstFacts.toughness, 3);
    EXPECT_EQ(secondFacts.power, 4); // 2/2 then the spliced +2/+2
    EXPECT_EQ(secondFacts.toughness, 4);

    // The whole resolve (the host's link and the spliced one) undoes as one unit.
    GameEventStorage undoGes;
    ASSERT_EQ(undo(p, undoGes), Response::RespOk);
    EXPECT_EQ(serverrules::factsOf(server.library, first, true).power, 2);
    EXPECT_EQ(serverrules::factsOf(server.library, second, true).power, 2);
}

TEST_F(SpliceTest, ASplicedCardFollowsItsOwnSVarChainNotTheHosts)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Draw Splice", ZoneNames::HAND), nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Draw Host", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 2, 0, 0, 1);
    GameEventStorage payGes;
    ASSERT_TRUE(pay(p, spell, payGes).response.paid());
    const int before = deckSize(p);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    // Host: 1 + its DBDraw 1. Spliced: 1 + its own DBDraw 3 (not the host's 1).
    EXPECT_EQ(before - deckSize(p), 6);
}

TEST_F(SpliceTest, ASplicedCardDoesNotReplaceTheHostsSVar)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test X Three", ZoneNames::HAND), nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test X Host", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 2, 0, 0, 1);
    GameEventStorage payGes;
    ASSERT_TRUE(pay(p, spell, payGes).response.paid());
    const int before = deckSize(p);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    // The host draws its X (1); the spliced card draws its own X (3).
    EXPECT_EQ(before - deckSize(p), 4);
}

TEST_F(SpliceTest, TwoSplicedCardsWithTheSameSVarNameEachReadTheirOwn)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test X One", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(p, "Test X Three", ZoneNames::HAND), nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Plain Arcane", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    GameEventStorage ansGes;
    // Pick both, in hand order: X One first.
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0, 1}, ansGes), Response::RespOk);

    setPool(p, 0, 1, 0, 0, 2);
    GameEventStorage payGes;
    ASSERT_TRUE(pay(p, spell, payGes).response.paid());
    const int before = deckSize(p);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    // Host draws 1; X One draws 1; X Three draws 3. Neither spliced X overwrites the other.
    EXPECT_EQ(before - deckSize(p), 5);
}

TEST_F(SpliceTest, ASplicedEffectWithATargetNeedsItsOwnArrow)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Target Splice", ZoneNames::HAND), nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Plain Arcane", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 1, 0, 0, 1);
    GameEventStorage payGes;
    ASSERT_TRUE(pay(p, spell, payGes).response.paid());

    GameEventStorage resGes;
    EXPECT_EQ(resolve(p, spell, resGes), Response::RespContextError);
    EXPECT_TRUE(refusalOf(resGes).contains(QStringLiteral("arrow"))) << refusalOf(resGes).toStdString();
}

TEST_F(SpliceTest, ASplicedSVarSurvivesAPauseInTheMiddleOfTheChain)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test X Three", ZoneNames::HAND), nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Pause Host", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 2, 0, 0, 1);
    GameEventStorage payGes;
    ASSERT_TRUE(pay(p, spell, payGes).response.paid());
    const int before = deckSize(p);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    // The discard asks which card to discard, so the resolve stops before the spliced link and continues on the
    // answer.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPending(game, p, 0), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    // The host drew 1 before the pause; the spliced card's X (3, renamed Spliced0_X because the host has an X) is
    // still readable after it.
    EXPECT_EQ(before - deckSize(p), 4);
}

TEST_F(SpliceTest, APausedResolveResumesWithTheSplicedSvars)
{
    // The state a pause after the splice chain was expanded saves: the remaining Draw link reads its card's renamed
    // X. Resuming must carry the spliced SVars, or the amount can't be worked out and the resolve refuses.
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Plain Arcane", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const auto lookup = server.library.find(QStringLiteral("Test Plain Arcane"));
    ASSERT_TRUE(lookup);

    auto resume = std::make_shared<resolvepause::PauseResumeState>();
    resume->face = lookup.script->faces[lookup.face];
    const rules::ScriptAbility draw = rules::ScriptAbility::parse(QStringLiteral("DB$ Draw | NumCards$ Spliced0_X"));
    ASSERT_TRUE(draw.isValid());
    resume->links = {draw};
    resume->gates = {draw};
    resume->nextLinkIndex = 0;
    resume->splicedSvars.insert(QStringLiteral("Spliced0_X"), QStringLiteral("Number$2"));

    resolvepause::PausedResolve paused;
    paused.resume = resume;
    PendingResolve pending;
    pending.casterId = p->getPlayerId();
    pending.cardId = spell->getId();

    PromptCursor cursor;
    cursor.canPause = true;
    bool stillPaused = false;
    GameEventStorage ges;
    const int before = deckSize(p);
    ASSERT_EQ(resolvepause::resumeSegment(game, pending, paused, {}, cursor, ges, /*planOnly=*/false, stillPaused),
              QString());
    EXPECT_EQ(before - deckSize(p), 2);
}

} // namespace
