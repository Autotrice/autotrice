/** @file flashback_test.cpp
 *  @brief Tests for Flashback, Escape and Unearth (ALT-S2): a spell cast from the graveyard is priced with its
 *         alternative cost and, with Flashback, exiled when it leaves the stack; Unearth returns the card with haste
 *         and exiles it at the end step or when it would leave. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_support_move_verdict.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// `RNG_Abstract *rng = nullptr;` comes from the shared test helpers; defining it here would be a duplicate symbol.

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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"flasher", "Name:Test Flasher\nManaCost:R\nTypes:Instant\nK:Flashback:1 R\nA:SP$ GainLife | Cost$ R | Defined$ "
                "You | LifeAmount$ 2\n"},
    {"beamer", "Name:Test Beamer\nManaCost:3 R\nTypes:Instant\nK:Beam me up:1 R\nA:SP$ GainLife | Cost$ 3 R | Defined$ "
               "You | LifeAmount$ 2\n"},
    {"plainspell",
     "Name:Test Plain Spell\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | Cost$ R | Defined$ You | LifeAmount$ 2\n"},
    {"escaper", "Name:Test Escaper\nManaCost:R\nTypes:Instant\nK:Escape:R ExileFromGrave<2/Card.Other>\nA:SP$ GainLife "
                "| Cost$ R | Defined$ You | LifeAmount$ 2\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:2 R\nTypes:Creature Bird\nPT:2/2\nK:Unearth:R\n"},
    {"dearer", "Name:Test Dear Phoenix\nManaCost:2 R\nTypes:Creature Bird\nPT:2/2\nK:Unearth:1 R\n"},
    {"tools", "Name:Test Tools\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ ReduceCost | ValidCard$ Creature.YouOwn+inZoneGraveyard | Type$ Ability | Amount$ 1 | "
              "Description$ Activated abilities of creature cards in your graveyard cost {1} less.\n"},
    {"stone", "Name:Test Stone\nManaCost:3\nTypes:Artifact\n"
              "S:Mode$ ReduceCost | ValidCard$ Creature | Type$ Ability | Amount$ 1 | "
              "Description$ Activated abilities of creatures cost {1} less.\n"},
    {"odd", "Name:Test Odd Unearth\nManaCost:2\nTypes:Creature Bird\nPT:1/1\nK:Unearth:Frobnicate<2>\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Flasher", "Test Beamer", "Test Plain Spell", "Test Escaper", "Test Phoenix",
                             "Test Odd Unearth", "Test Dear Phoenix", "Test Tools", "Test Stone"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Mountain", "main");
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

class ActivateAbilityTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += pool(player, QString::fromLatin1(name));
        }
        return n;
    }

    struct Tapped
    {
        Response::ResponseCode code;
        Response_TapForMana response;
        bool hasResponse = false;
    };

    static Tapped tap(Server_Player *player,
                      const Server_Card *card,
                      GameEventStorage &ges,
                      int ability = 0,
                      const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &c : choice) {
            cmd.add_choice(c.toStdString());
        }
        ResponseContainer rc(0);
        Tapped result;
        result.code = player->cmdTapForMana(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QString reasonOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        const auto notices = noticesOf(ges, type);
        return notices.isEmpty() ? QString() : QString::fromStdString(notices.first().reason());
    }
};

class AltCastTest : public ActivateAbilityTest
{
protected:
    /// Moves the first card called @p name from hand or library into player 0's graveyard.
    Server_Card *toGrave(const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const int id = cards[i]->getId();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : id);
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move},
                                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
                              Response::RespOk);
                    return zone(players[0], ZoneNames::GRAVE)->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Casts by dragging the graveyard card onto the stack and returns it there.
    Server_Card *castFromGrave(Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move},
                                       zone(players[0], ZoneNames::STACK), 0, 0),
                  Response::RespOk);
        return zone(players[0], ZoneNames::STACK)->getCards().isEmpty()
                   ? nullptr
                   : zone(players[0], ZoneNames::STACK)->getCards().last();
    }

    Response_PayCost preview(Server_Card *spell)
    {
        Command_PayCost pay;
        pay.set_card_id(spell->getId());
        pay.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdPayCost(pay, rc, ges), Response::RespOk);
        auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? *re : Response_PayCost();
    }

    Response::ResponseCode resolve(Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode unearth(Server_Card *card, GameEventStorage &ges, bool payCost)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_zone("grave");
        cmd.set_unearth(true);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    void addPool(const char *counter, int n)
    {
        for (Server_Counter *c : players[0]->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                (void)c->setCount(c->getCount() + n);
            }
        }
    }
};

TEST_F(AltCastTest, FlashbackSpellIsPricedWithItsFlashbackCost)
{
    startGame();
    Server_Card *spell = castFromGrave(toGrave(QStringLiteral("Test Flasher")));
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getCastFromZone(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(preview(spell).cost(), "1 R");
}

TEST_F(AltCastTest, FlashbackSpellIsExiledWhenItResolves)
{
    startGame();
    Server_Card *spell = castFromGrave(toGrave(QStringLiteral("Test Flasher")));
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    const auto notices = noticesOf(ges, Event_GameLogNotice::ALT_CAST_EXILED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].reason(), "flashback");
    EXPECT_EQ(notices[0].card_name(), "Test Flasher");
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(AltCastTest, FlashbackResolveCanBeUndone)
{
    startGame();
    Server_Card *spell = castFromGrave(toGrave(QStringLiteral("Test Flasher")));
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges2), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(AltCastTest, FlashbackSpellCastFromHandGoesToTheGraveyard)
{
    startGame();
    Server_Card *flasher = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::DECK)->getCards()) {
        if (c->getName() == QLatin1String("Test Flasher")) {
            flasher = c;
        }
    }
    ASSERT_NE(flasher, nullptr);
    Server_Card *inGrave = toGrave(QStringLiteral("Test Flasher"));
    ASSERT_NE(inGrave, nullptr);
    // Moved onto the stack from the graveyard but through the library first: the cast zone is the last one.
    CardToMove move;
    move.set_card_id(inGrave->getId());
    GameEventStorage ges0;
    ASSERT_EQ(players[0]->moveCard(ges0, zone(players[0], ZoneNames::GRAVE), {&move}, zone(players[0], ZoneNames::HAND),
                                   0, 0),
              Response::RespOk);
    Server_Card *inHand = zone(players[0], ZoneNames::HAND)->getCards().last();
    CardToMove cast;
    cast.set_card_id(inHand->getId());
    GameEventStorage ges1;
    ASSERT_EQ(players[0]->moveCard(ges1, zone(players[0], ZoneNames::HAND), {&cast}, zone(players[0], ZoneNames::STACK),
                                   0, 0),
              Response::RespOk);
    Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCards().last();
    EXPECT_EQ(preview(spell).cost(), "R");
    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::ALT_CAST_EXILED).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
}

TEST_F(AltCastTest, GraveyardCastWithoutFlashbackStaysAtItsOwnCost)
{
    startGame();
    Server_Card *spell = castFromGrave(toGrave(QStringLiteral("Test Plain Spell")));
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(preview(spell).cost(), "R");
    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::ALT_CAST_EXILED).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(AltCastTest, EscapeIsPricedWithoutItsExilePartAndStaysInTheGraveyard)
{
    startGame();
    Server_Card *spell = castFromGrave(toGrave(QStringLiteral("Test Escaper")));
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(preview(spell).cost(), "R");
    GameEventStorage ges;
    ASSERT_EQ(resolve(spell, ges), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::ALT_CAST_EXILED).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(AltCastTest, EscapeAsksWhichGraveyardCardsToExileAndUndoReturnsThem)
{
    startGame();
    Server_Card *spell = castFromGrave(toGrave(QStringLiteral("Test Escaper")));
    Server_Card *first = toGrave(QStringLiteral("Test Flasher"));
    Server_Card *second = toGrave(QStringLiteral("Test Plain Spell"));
    ASSERT_TRUE(first && second && spell);
    const int firstId = first->getId();
    const int secondId = second->getId();
    addPool("r", 1);
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    pay.mutable_payment()->set_r(1); // Escape is a cost keyword: the server leaves the choice to the payer
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPayCost(pay, rc, ges), Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    EXPECT_EQ(prompt->spec.options.size(), 2) << "the other graveyard cards may pay";
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0) << "nothing moves before the answer";

    Command_PromptResponse answer;
    answer.set_prompt_id(prompt->promptId);
    answer.add_option(0);
    answer.add_option(1);
    ResponseContainer rcAnswer(0);
    GameEventStorage answerGes;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rcAnswer, answerGes), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(totalPool(players[0]), 0);

    Command_UndoMana undo;
    ResponseContainer rcUndo(0);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rcUndo, undoGes), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(firstId), nullptr);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(secondId), nullptr);
    EXPECT_EQ(totalPool(players[0]), 1);
}

TEST_F(AltCastTest, UnearthPaysReturnsWithHasteAndExilesAtTheEndStep)
{
    startGame();
    Server_Card *card = toGrave(QStringLiteral("Test Phoenix"));
    ASSERT_NE(card, nullptr);
    addPool("r", 1);
    GameEventStorage ges;
    ASSERT_EQ(unearth(card, ges, true), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *back = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(back->getName(), "Test Phoenix");
    EXPECT_TRUE(back->isUnearthed());
    EXPECT_TRUE(game->eotSummaryOf(players[0]->getPlayerId(), back->getId()).contains(QStringLiteral("Haste")));
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());

    game->setActivePhase(10);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().first()->getName(), "Test Phoenix");
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

// CR 109.2: "creatures" are permanents, so that discount doesn't reach a card in the graveyard; one that names creature
// cards in the graveyard (Embalmer's Tools) does.
TEST_F(AltCastTest, OnlyADiscountForGraveyardCardsMakesUnearthCheaper)
{
    startGame();
    Server_Card *card = toGrave(QStringLiteral("Test Dear Phoenix"));
    ASSERT_NE(card, nullptr);
    ASSERT_NE(put(players[0], QStringLiteral("Test Stone")), nullptr);
    addPool("r", 1);
    GameEventStorage shortPool;
    EXPECT_EQ(unearth(card, shortPool, true), Response::RespContextError);
    EXPECT_EQ(totalPool(players[0]), 1);
    ASSERT_NE(put(players[0], QStringLiteral("Test Tools")), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(unearth(card, ges, true), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(AltCastTest, UnearthedPermanentThatWouldDieIsExiledInstead)
{
    startGame();
    Server_Card *card = toGrave(QStringLiteral("Test Phoenix"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(unearth(card, ges, false), Response::RespOk);
    Server_Card *back = zone(players[0], ZoneNames::TABLE)->getCards().first();
    const auto verdict =
        effectsupport::moveVerdict(*server.getCardScriptLibrary(), {players[0], players[1]}, back, players[0],
                                   players[0], QStringLiteral("Battlefield"), QStringLiteral("Graveyard"));
    EXPECT_EQ(verdict.zone, QString(ZoneNames::EXILE));
    EXPECT_EQ(verdict.redirector, back);
}

TEST_F(AltCastTest, ShortPoolChangesNothing)
{
    startGame();
    Server_Card *card = toGrave(QStringLiteral("Test Phoenix"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(unearth(card, ges, true), Response::RespContextError);
    EXPECT_FALSE(reasonOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(card->getId()), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(AltCastTest, UnearthCostThePayerCannotReadChangesNothing)
{
    startGame();
    Server_Card *card = toGrave(QStringLiteral("Test Odd Unearth"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(unearth(card, ges, true), Response::RespContextError); // the payer refuses a cost it cannot read
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(card->getId()), nullptr);
}

TEST_F(AltCastTest, CardWithoutUnearthIsRefused)
{
    startGame();
    Server_Card *card = toGrave(QStringLiteral("Test Plain Spell"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(unearth(card, ges, false), Response::RespContextError);
}

TEST_F(AltCastTest, AutomationOffDoesNothing)
{
    startGame(false);
    Server_Card *card = toGrave(QStringLiteral("Test Phoenix"));
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(unearth(card, ges, false), Response::RespFunctionNotAllowed);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(card->getId()), nullptr);
}

} // namespace

TEST_F(AltCastTest, BeamMeUpIsPricedWithItsCostAskedForACreatureAndExiledOnResolution)
{
    startGame();
    Server_Card *creature = put(players[0], QStringLiteral("Test Phoenix"));
    ASSERT_NE(creature, nullptr);
    const int creatureId = creature->getId();
    Server_Card *spell = castFromGrave(toGrave(QStringLiteral("Test Beamer")));
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(preview(spell).cost(), "1 R");
    addPool("r", 2);
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    pay.mutable_payment()->set_r(2);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPayCost(pay, rc, ges), Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    EXPECT_EQ(prompt->spec.options.size(), 1);
    Command_PromptResponse answer;
    answer.set_prompt_id(prompt->promptId);
    answer.add_option(0);
    ResponseContainer rcAnswer(0);
    GameEventStorage answerGes;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rcAnswer, answerGes), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_NE(zone(players[0], ZoneNames::HAND)->getCard(creatureId), nullptr) << "the creature returned to hand";

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(spell, resolveGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(AltCastTest, BeamMeUpWithoutACreatureToReturnIsRefused)
{
    startGame();
    Server_Card *spell = castFromGrave(toGrave(QStringLiteral("Test Beamer")));
    ASSERT_NE(spell, nullptr);
    addPool("r", 2);
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    pay.mutable_payment()->set_r(2);
    ResponseContainer rc(0);
    GameEventStorage ges;
    players[0]->cmdPayCost(pay, rc, ges);
    EXPECT_EQ(totalPool(players[0]), 2) << "nothing was paid";
}
