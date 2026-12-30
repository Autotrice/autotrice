/** @file t8_575_prototype_other_cost_colour_and_size_test.cpp
 *  @brief K:Prototype:<cost>:<P>:<T> (CR 702.160): a creature cast for its prototype cost is that mana cost, colour
 *         and size while it is on the stack and the battlefield; cast normally it is the printed card.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/trigger_spellcast.h>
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
    {"proxy", "Name:Test Proxy\nManaCost:7\nTypes:Artifact Creature Construct\nPT:4/3\nK:Prototype:1 U U:2:1\n"},
    {"twin",
     "Name:Test Twin\nManaCost:3 U\nTypes:Sorcery\nA:SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell\n"},
    {"aether", "Name:Test Aether\nManaCost:2 U\nTypes:Enchantment\n"
               "R:Event$ Moved | ValidCard$ Creature.Blue+powerLE2 | Destination$ Battlefield | ReplaceWith$ Tap | "
               "ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
               "SVar:Tap:DB$ Tap | Defined$ ReplacedCard | ETB$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Proxy", "main");
    deck.addCard("Test Twin", "main");
    deck.addCard("Test Aether", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kEndStep = 10;

class PrototypeTest : public ::testing::Test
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

    /// Pays for @p spell from a pool of @p blue blue mana; @p alt picks the prototype cost.
    Response_PayCost pay(Server_Player *player, const Server_Card *spell, bool alt, int blue)
    {
        setPool(player, "u", blue);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        ResponseContainer rc(0);
        GameEventStorage ges;
        player->cmdPayCost(cmd, rc, ges);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? *response : Response_PayCost();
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

    /// Casts "Test Proxy" (prototyped or normally) and lets it resolve onto the battlefield.
    Server_Card *cast(Server_Player *player, bool prototype)
    {
        Server_Card *card = put(player, "Test Proxy", ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        move(player, card, ZoneNames::HAND, ZoneNames::STACK);
        const Response_PayCost response = pay(player, card, prototype, prototype ? 3 : 7);
        EXPECT_TRUE(response.paid());
        return card;
    }

    int manaValue(const Server_Card *card)
    {
        const rules::CardFace *face = serverrules::faceOf(server.library, card);
        return face ? rules::ManaCost::parse(face->manaCost).manaValue() : -1;
    }
};

TEST_F(PrototypeTest, PrototypedSpellIsBlueTwoOneWithManaValueThreeOnTheStack)
{
    startGame();
    Server_Card *card = cast(players[0], true);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(card->isPrototyped());
    int power = 0, toughness = 0;
    ASSERT_TRUE(serverrules::basePtOf(server.library, card, power, toughness));
    EXPECT_EQ(power, 2);
    EXPECT_EQ(toughness, 1);
    EXPECT_EQ(manaValue(card), 3);
    const rules::SpellFacts facts = serverrules::spellFactsOf(server.library, card, true);
    EXPECT_TRUE(facts.colorsKnown);
    EXPECT_EQ(facts.colors, QStringList{"Blue"});
}

TEST_F(PrototypeTest, PrototypedValuesStayOnTheBattlefield)
{
    startGame();
    Server_Card *card = cast(players[0], true);
    ASSERT_NE(card, nullptr);
    enter(players[0], card);
    ASSERT_EQ(card->getZone()->getName(), QString(ZoneNames::TABLE));
    int power = 0, toughness = 0;
    ASSERT_TRUE(serverrules::basePtOf(server.library, card, power, toughness));
    EXPECT_EQ(power, 2);
    EXPECT_EQ(toughness, 1);
    EXPECT_EQ(manaValue(card), 3);
    EXPECT_EQ(serverrules::spellFactsOf(server.library, card, true).colors, QStringList{"Blue"});
}

TEST_F(PrototypeTest, NormalCastIsFourThreeWithManaValueSeven)
{
    startGame();
    Server_Card *card = cast(players[0], false);
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(card->isPrototyped());
    int power = 0, toughness = 0;
    ASSERT_TRUE(serverrules::basePtOf(server.library, card, power, toughness));
    EXPECT_EQ(power, 4);
    EXPECT_EQ(toughness, 3);
    EXPECT_EQ(manaValue(card), 7);
    EXPECT_EQ(serverrules::spellFactsOf(server.library, card, true).colors, QStringList{});
}

TEST_F(PrototypeTest, PrototypeCostIsOnlyTakenFromHand)
{
    startGame();
    const QList<rules::AlternativeCostStatic> alts = rules::AlternativeCostStatic::forSpell(
        *serverrules::faceOf(server.library, put(players[0], "Test Proxy", ZoneNames::HAND)));
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts.first().prototype);
    Server_Card *card = put(players[0], "Test Proxy", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    move(players[0], card, ZoneNames::GRAVE, ZoneNames::STACK);
    card = zone(players[0], ZoneNames::STACK)->getCards().last();
    EXPECT_FALSE(pay(players[0], card, true, 3).paid());
    EXPECT_FALSE(card->isPrototyped());
}

TEST_F(PrototypeTest, LeavingTheBattlefieldEndsIt)
{
    startGame();
    Server_Card *card = cast(players[0], true);
    ASSERT_NE(card, nullptr);
    enter(players[0], card);
    move(players[0], card, ZoneNames::TABLE, ZoneNames::GRAVE);
    Server_Card *back = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        back = c;
    }
    ASSERT_NE(back, nullptr);
    EXPECT_FALSE(back->isPrototyped());
    EXPECT_EQ(manaValue(back), 7);
}

TEST_F(PrototypeTest, UndoingPaymentClearsPrototype)
{
    startGame();
    Server_Card *card = cast(players[0], true);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(card->isPrototyped());
    GameCommand command;
    command.MutableExtension(Command_UndoMana::ext);
    EXPECT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_FALSE(card->isPrototyped());
}

TEST_F(PrototypeTest, ACopyOfAPrototypedSpellHasThePrototypeValues)
{
    startGame();
    Server_Card *original = cast(players[0], true);
    ASSERT_NE(original, nullptr);
    Server_Card *twin = put(players[0], "Test Twin", ZoneNames::STACK);
    ASSERT_NE(twin, nullptr);
    GameCommand command;
    auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(players[0]->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(twin->getId());
    arrow->set_target_player_id(players[0]->getPlayerId());
    arrow->set_target_zone(ZoneNames::STACK);
    arrow->set_target_card_id(original->getId());
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    resolveCard(players[0], twin);
    Server_Card *copy = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->getDestroyOnZoneChange()) {
            copy = c;
        }
    }
    ASSERT_NE(copy, nullptr);
    int power = 0, toughness = 0;
    ASSERT_TRUE(serverrules::basePtOf(server.library, copy, power, toughness));
    EXPECT_EQ(power, 2);
    EXPECT_EQ(toughness, 1);
    EXPECT_EQ(manaValue(copy), 3);
}

TEST_F(PrototypeTest, APermanentThatEntersAsACopyOfAnUnprototypedCardKeepsTheCopiedFullFace)
{
    startGame();
    Server_Card *clone = cast(players[0], true); // itself cast prototyped
    ASSERT_NE(clone, nullptr);
    ASSERT_TRUE(clone->isPrototyped());
    clone->setCopyOf("Test Proxy"); // enters as a copy of a normally cast Test Proxy (not a token)
    EXPECT_EQ(manaValue(clone), 7);
    int power = 0, toughness = 0;
    ASSERT_TRUE(serverrules::basePtOf(server.library, clone, power, toughness));
    EXPECT_EQ(power, 4);
    EXPECT_EQ(toughness, 3);
}

TEST_F(PrototypeTest, APrototypedPermanentIsNotCopiedByTheServer)
{
    startGame();
    Server_Card *card = cast(players[0], true);
    ASSERT_NE(card, nullptr);
    enter(players[0], card);
    EXPECT_FALSE(effecthandlers::copyBlockReason(server.library, card).isEmpty());
    card->setPrototyped(false);
    EXPECT_TRUE(effecthandlers::copyBlockReason(server.library, card).isEmpty());
}

TEST_F(PrototypeTest, AnUnpaidPrototypeCastLeavesTheSpellUnprototyped)
{
    startGame();
    Server_Card *card = put(players[0], "Test Proxy", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    move(players[0], card, ZoneNames::HAND, ZoneNames::STACK);
    const Response_PayCost response = pay(players[0], card, true, 1); // 1 U of the 1 U U it needs
    EXPECT_FALSE(response.paid());
    EXPECT_FALSE(card->isPrototyped());
}

/// #4651: choosing the prototype cost makes the spell prototyped while it is priced (CR 601.2b, 718.3a); a payment
/// that falls through puts it back. A BoardEvalScope open around the attempt kept the prototyped facts (mana value 3,
/// 2/1, blue) and answered with them after the spell was the printed card again (mana value 7, 4/3, CR 702.160a).
TEST_F(PrototypeTest, AnUnpaidPrototypeCastLeavesNoPrototypedFactsInAnOpenScope)
{
    startGame();
    Server_Card *card = put(players[0], "Test Proxy", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    move(players[0], card, ZoneNames::HAND, ZoneNames::STACK);
    const serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_FALSE(pay(players[0], card, true, 1).paid()); // 1 U of the 1 U U it needs
    ASSERT_FALSE(card->isPrototyped());
    const rules::CardFacts facts = serverrules::factsOf(server.library, card, true);
    EXPECT_TRUE(facts.cmcKnown);
    EXPECT_EQ(facts.cmc, 7);
    EXPECT_EQ(facts.power, 4);
    EXPECT_EQ(facts.toughness, 3);
    EXPECT_FALSE(facts.colors.contains(QStringLiteral("Blue")));
}

TEST_F(PrototypeTest, AnEnterReplacementSeesThePrototypeColourAndPower)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Aether"), nullptr);
    Server_Card *card = cast(players[0], true);
    ASSERT_NE(card, nullptr);
    resolveCard(players[0], card);
    ASSERT_EQ(card->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_TRUE(card->getTapped());
}

TEST_F(PrototypeTest, AnEnterReplacementSeesTheNormalCastAsColourless)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Aether"), nullptr);
    Server_Card *card = cast(players[0], false);
    ASSERT_NE(card, nullptr);
    resolveCard(players[0], card);
    ASSERT_EQ(card->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_FALSE(card->getTapped());
}

TEST_F(PrototypeTest, APrototypeCardPaidByHandIsNoticedAsItEnters)
{
    startGame();
    Server_Card *card = put(players[0], "Test Proxy", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    move(players[0], card, ZoneNames::HAND, ZoneNames::STACK);
    card = zone(players[0], ZoneNames::STACK)->getCards().last();
    EXPECT_EQ(enter(players[0], card).filter(QStringLiteral("prototype")).size(), 1);
}

TEST_F(PrototypeTest, APaidPrototypeCardEntersWithoutTheNotice)
{
    startGame();
    Server_Card *card = cast(players[0], false);
    ASSERT_NE(card, nullptr);
    EXPECT_TRUE(enter(players[0], card).filter(QStringLiteral("prototype")).isEmpty());
}

/// The prototype's face is cached by address. A new face at an old address must not bring back the old abilities.
TEST_F(PrototypeTest, NewAbilitiesAtAnOldAddressAreRead)
{
    Server_Card card({"Test Proxy", ""}, 1, 0, 0);
    card.setPrototyped(true);
    const auto proxy = server.library.find(QStringLiteral("Test Proxy"));
    auto &printed = const_cast<rules::CardFace &>(proxy.script->faces[proxy.face]);
    for (const char *amount : {"1", "2"}) {
        printed.statics = {rules::ScriptAbility::parse(
            QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AddPower$ %1").arg(QLatin1String(amount)))};
        const rules::CardFace *face = serverrules::printedFaceOf(server.library, &card);
        ASSERT_NE(face, nullptr);
        EXPECT_EQ(face->pt, QStringLiteral("2/1"));
        ASSERT_EQ(face->statics.size(), 1);
        EXPECT_EQ(face->statics.first().param("AddPower"), QLatin1String(amount));
    }
}

} // namespace
