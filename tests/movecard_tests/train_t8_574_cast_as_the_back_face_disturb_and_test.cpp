/** @file train_t8_574_cast_as_the_back_face_disturb_and_test.cpp
 *  @brief Disturb (CR 702.146) and More Than Meets the Eye (CR 702.162): the card is cast as its back face for the
 *         keyword's cost, from the graveyard or from hand; a back face is never priced as its own "no cost".
 *  @ingroup Tests
 */

#include "game/effect_support_move_verdict.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng;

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            seen.append(event);
        }
    }
    QList<GameEvent> seen; ///< every game event this client was sent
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
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"angler", "Name:Test Angler\nManaCost:1 U\nTypes:Creature Human Peasant\nPT:2/1\nK:Disturb:1 U\n"
               "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
               "Name:Test Drifter\nManaCost:no cost\nTypes:Creature Spirit\nPT:1/2\nK:Flying\n"
               "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | ReplaceWith$ Exile | "
               "Description$ If CARDNAME would be put into a graveyard from anywhere, exile it instead.\n"
               "SVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"robot", "Name:Test Robot\nManaCost:1 R W\nTypes:Artifact Creature Robot\nPT:2/2\nK:More Than Meets the Eye:R "
              "W\nAlternateMode:DoubleFaced\n\nALTERNATE\n\n"
              "Name:Test Coupe\nManaCost:no cost\nColors:red,white\nTypes:Artifact Vehicle\nPT:2/2\n"},
    {"lamp", "Name:Test Spirit Lamp\nManaCost:1\nTypes:Artifact\n"
             "S:Mode$ ReduceCost | ValidCard$ Spirit | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"echo", "Name:Test Echo Disturb\nManaCost:2\nTypes:Creature Bear\nPT:1/1\nK:Disturb:1\n"
             "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
             "Name:Test Echo Back\nManaCost:no cost\nTypes:Sorcery\n"
             "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | ReplaceWith$ Exile | "
             "Description$ If CARDNAME would be put into a graveyard from anywhere, exile it instead.\n"
             "SVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"
             "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBBack\n"
             "SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | Destination$ Hand\n"},
    {"static", "Name:Test Static Disturb\nManaCost:3\nTypes:Creature Bear\nPT:2/2\n"
               "S:Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ Card.Self | ValidPlayer$ You | Cost$ 1 | "
               "EffectZone$ Graveyard | CastFace$ Back | CastMode$ Disturb | Description$ Disturb {1}\n"
               "AlternateMode:DoubleFaced\n\nALTERNATE\n\n"
               "Name:Test Static Back\nManaCost:no cost\nTypes:Creature Spirit\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Angler", "Test Robot", "Test Static Disturb", "Test Spirit Lamp", "Test Echo Disturb"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Mountain", "main");
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BackFaceTest : public ::testing::Test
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        if (qstrcmp(to, ZoneNames::STACK) == 0) {
            // A spell is cast from the hand (dash is for a hand cast only): draw it there first if it is in the
            // library.
            bool inHand = false;
            for (const Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                inHand = inHand || card->getName() == name;
            }
            if (!inHand) {
                put(player, name, ZoneNames::HAND);
            }
        }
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode code = send(player, command, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Pays for @p spell with exactly the pool @p mana (u, r, w, x = generic-capable colourless); @p alt picks the
    /// alternative cost. Returns the response; the pool is what is left in it afterwards via leftover().
    Response_PayCost
    pay(Server_Player *player, const Server_Card *spell, bool alt, int u, int r = 0, int w = 0, int x = 0)
    {
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            setPool(player, name, 0);
        }
        setPool(player, "u", u);
        setPool(player, "r", r);
        setPool(player, "w", w);
        setPool(player, "x", x);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdPayCost(cmd, rc, ges);
        ges.sendToGame(game);
        lastCode = code;
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? *response : Response_PayCost();
    }

    static int leftover(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, name);
        }
        return n;
    }

    Response::ResponseCode lastCode = Response::RespOk;

    /// Moves @p card between zones of @p player, naming the face the client asks for.
    Server_Card *
    moveTo(Server_Player *player, Server_Card *card, const char *from, const char *to, const char *face = nullptr)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        if (face) {
            cardToMove.set_active_face(face);
        }
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
        return zone(player, to)->getCards().isEmpty() ? nullptr : zone(player, to)->getCards().last();
    }

    /// Moves @p card from the stack to its controller's battlefield; returns what is left to be done by hand.
    QStringList enter(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                reasons << QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return reasons;
    }

    void resolveCard(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        EXPECT_EQ(send(player, command), Response::RespOk);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    void resolveOnlyOffer(Server_Player *player)
    {
        const QList<Server_Card *> all = offers(player);
        ASSERT_EQ(all.size(), 1);
        resolveCard(player, all.first());
    }

    static bool in(Server_Player *player, const char *name, const Server_Card *card)
    {
        return zone(player, name)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

TEST_F(BackFaceTest, DisturbCastFromTheGraveyardChargesTheDisturbCostAsTheBackFace)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Angler", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = moveTo(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(pay(p, spell, true, 1, 0, 0, 1).paid()) << "{1}{U}";
    EXPECT_EQ(leftover(p), 0);
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Drifter"));
    EXPECT_TRUE(enter(p, spell).isEmpty());
    ASSERT_TRUE(in(p, ZoneNames::TABLE, spell));
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Drifter")) << "the back face is on the battlefield";
}

TEST_F(BackFaceTest, ABackFaceThatDiesIsExiledNotPutIntoTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Angler", ZoneNames::GRAVE);
    Server_Card *spell = moveTo(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_TRUE(pay(p, spell, true, 1, 0, 0, 1).paid());
    ASSERT_TRUE(enter(p, spell).isEmpty());
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(spell->getId());
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    cmd->set_x(0);
    cmd->set_y(0);
    EXPECT_EQ(send(p, command), Response::RespOk);
    EXPECT_TRUE(zone(p, ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);
}

TEST_F(BackFaceTest, UndoingTheDisturbPaymentPutsTheFrontFaceBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Angler", ZoneNames::GRAVE);
    Server_Card *spell = moveTo(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_TRUE(pay(p, spell, true, 1, 0, 0, 1).paid());
    ASSERT_EQ(spell->getActiveFace(), QStringLiteral("Test Drifter"));
    GameCommand command;
    command.MutableExtension(Command_UndoMana::ext);
    EXPECT_EQ(send(p, command), Response::RespOk);
    EXPECT_TRUE(spell->getActiveFace().isEmpty() || spell->getActiveFace() == QStringLiteral("Test Angler"));
    EXPECT_EQ(leftover(p), 2) << "the cost is refunded";
    // The face was unset before the cast: clients are told with an empty value, not left showing the back face.
    bool resetSent = false;
    for (const GameEvent &event : uis[1]->seen) {
        if (event.HasExtension(Event_SetCardAttr::ext)) {
            const Event_SetCardAttr &attr = event.GetExtension(Event_SetCardAttr::ext);
            resetSent = resetSent || (attr.attribute() == AttrActiveFace && attr.attr_value().empty());
        }
    }
    EXPECT_TRUE(resetSent);
}

TEST_F(BackFaceTest, CostReducersJudgeTheBackFaceOfADisturbCast)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Spirit Lamp"), nullptr);
    Server_Card *card = put(p, "Test Angler", ZoneNames::GRAVE);
    Server_Card *spell = moveTo(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    // The Spirit back face is {1}{U} less {1}; the Human Peasant front face would not be reduced.
    const Response_PayCost r = pay(p, spell, true, 1);
    EXPECT_TRUE(r.paid()) << "{U}" << r.DebugString();
    EXPECT_EQ(leftover(p), 0);
}

TEST_F(BackFaceTest, ABackFaceOnTheStackWithoutAnAlternativeCostIsNotPricedAsFree)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Angler", ZoneNames::GRAVE);
    Server_Card *spell = moveTo(p, card, ZoneNames::GRAVE, ZoneNames::STACK, "Test Drifter");
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(pay(p, spell, false, 1, 0, 0, 1).paid());
    EXPECT_EQ(leftover(p), 2) << "nothing was charged";
    // The same back face sent with the Disturb cost chosen is the Disturb cast.
    EXPECT_TRUE(pay(p, spell, true, 1, 0, 0, 1).paid());
    EXPECT_EQ(leftover(p), 0);
}

TEST_F(BackFaceTest, DisturbIsNotAvailableFromHand)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Angler", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_FALSE(pay(p, spell, true, 1, 0, 0, 1).paid());
    EXPECT_NE(spell->getActiveFace(), QStringLiteral("Test Drifter"));
}

TEST_F(BackFaceTest, ANormalCastOfTheFrontFaceIsUnchanged)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Angler", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(pay(p, spell, false, 1, 0, 0, 1).paid());
    EXPECT_NE(spell->getActiveFace(), QStringLiteral("Test Drifter"));
}

TEST_F(BackFaceTest, MoreThanMeetsTheEyeCastFromHandChargesItsCostAsTheBackFace)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Robot", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(pay(p, spell, true, 0, 1, 1, 0).paid()) << "{R}{W}, not {1}{R}{W}";
    EXPECT_EQ(leftover(p), 0);
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Coupe"));
    EXPECT_TRUE(enter(p, spell).isEmpty());
    ASSERT_TRUE(in(p, ZoneNames::TABLE, spell));
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Coupe"));
}

TEST_F(BackFaceTest, ACastFaceBackStaticWorksLikeTheKeyword)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Static Disturb", ZoneNames::GRAVE);
    Server_Card *spell = moveTo(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(pay(p, spell, true, 0, 0, 0, 1).paid());
    EXPECT_EQ(leftover(p), 0);
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Static Back"));
}

TEST_F(BackFaceTest, TheBackFaceOnTheStackHasTheFrontFacesManaValue)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Angler", ZoneNames::GRAVE);
    Server_Card *spell = moveTo(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_TRUE(pay(p, spell, true, 1, 0, 0, 1).paid());
    const rules::CardFacts facts = serverrules::factsOf(server.library, spell, true);
    ASSERT_TRUE(facts.cmcKnown);
    EXPECT_EQ(facts.cmc, 2) << "CR 712.8e: the front face's {1}{U}";
}

TEST_F(BackFaceTest, ADisturbSpellReturnedToHandIsNotExiled)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Echo Disturb", ZoneNames::GRAVE);
    Server_Card *spell = moveTo(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_TRUE(pay(p, spell, true, 0, 0, 0, 1).paid());
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Echo Back"));
    EXPECT_FALSE(spell->getExileInsteadOfGrave()) << "CR 702.146: only a move to a graveyard is replaced";
    resolveCard(p, spell);
    EXPECT_TRUE(zone(p, ZoneNames::EXILE)->getCards().isEmpty()) << "a bounce to hand is not a graveyard move";
}

TEST_F(BackFaceTest, ACounteredDisturbSpellIsExiledInsteadOfGoingToTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Angler", ZoneNames::GRAVE);
    Server_Card *spell = moveTo(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_TRUE(pay(p, spell, true, 1, 0, 0, 1).paid());
    const effectsupport::MoveVerdict verdict =
        effectsupport::moveVerdict(*server.getCardScriptLibrary(), {players[0], players[1]}, spell, p, p,
                                   QStringLiteral("Stack"), QStringLiteral("Graveyard"));
    EXPECT_EQ(verdict.zone, QString::fromLatin1(ZoneNames::EXILE)) << "the back face's own replacement";
    const effectsupport::MoveVerdict toHand =
        effectsupport::moveVerdict(*server.getCardScriptLibrary(), {players[0], players[1]}, spell, p, p,
                                   QStringLiteral("Stack"), QStringLiteral("Hand"));
    EXPECT_TRUE(toHand.zone.isEmpty());
}

TEST_F(BackFaceTest, ACounteredFrontFaceSpellStillGoesToTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = put(p, "Test Angler", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const effectsupport::MoveVerdict verdict =
        effectsupport::moveVerdict(*server.getCardScriptLibrary(), {players[0], players[1]}, spell, p, p,
                                   QStringLiteral("Stack"), QStringLiteral("Graveyard"));
    EXPECT_TRUE(verdict.zone.isEmpty());
}

TEST_F(BackFaceTest, MoreThanMeetsTheEyeCanBeCastFromTheCommandZone)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Robot", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    Server_Card *spell = moveTo(p, card, ZoneNames::HAND, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setCastInfo(ZoneNames::COMMAND, 0); // cast from the command zone
    EXPECT_TRUE(pay(p, spell, true, 0, 1, 1, 0).paid()) << "{R}{W} from the command zone";
    EXPECT_EQ(spell->getActiveFace(), QStringLiteral("Test Coupe"));
}

} // namespace
