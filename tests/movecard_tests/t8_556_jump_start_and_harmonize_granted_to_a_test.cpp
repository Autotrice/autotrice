/** @file t8_556_jump_start_and_harmonize_granted_to_a_test.cpp
 *  @brief t8-556: A Pump granting Harmonize or Jump-start to a targeted graveyard card is recorded where the server
 *         reads granted graveyard keywords, so the card is priced from it (Harmonize with the tap-a-creature
 *         reduction, Jump-start with its discard), cast from the graveyard, and exiled instead of going back there.
 *         Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

// The granted forms: a Pump aimed at a graveyard card that grants Harmonize (Songcrafter Mage) or Jump-start
// (Filigree Racer). The card is a {3}{G} instant so the harmonize tap has generic mana to reduce.
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"spell", "Name:Test Spell\nManaCost:3 G\nTypes:Instant\n"
              "A:SP$ GainLife | Cost$ 3 G | Defined$ You | LifeAmount$ 2\n"},
    {"harmonizer", "Name:Yard Harmonizer\nManaCost:R\nTypes:Sorcery\n"
                   "A:SP$ Pump | ValidTgts$ Instant.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | "
                   "KW$ Harmonize\n"},
    {"harmonizer-priced", "Name:Yard Priced Harmonizer\nManaCost:R\nTypes:Sorcery\n"
                          "A:SP$ Pump | ValidTgts$ Instant.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | "
                          "KW$ Harmonize:CardManaCost\n"},
    {"jumpstarter", "Name:Yard Jumpstarter\nManaCost:R\nTypes:Sorcery\n"
                    "A:SP$ Pump | ValidTgts$ Instant.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | "
                    "KW$ Jump-start\n"},
    {"reprieve", "Name:Test Reprieve\nManaCost:1 W\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Card.inZoneStack | "
                 "TgtZone$ Stack | Origin$ Stack | Destination$ Hand\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Spell", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Yard Harmonizer", "main");
        deck.addCard("Yard Priced Harmonizer", "main");
        deck.addCard("Yard Jumpstarter", "main");
        deck.addCard("Test Reprieve", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8556JumpStartAndHarmonizeGrantedToATest : public ::testing::Test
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
                    if (qstrcmp(from, to) == 0) {
                        return cards[i];
                    }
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

    /// Aims @p spell (on player 0's stack) at @p target, as a client's arrow does.
    void aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        ResponseContainer rc(0);
        ASSERT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    /// The reasons of the game-log notices the last resolve() left.
    QList<QString> lastNoticeReasons;

    /// Resolves @p card through the command path, answering each prompt with its first option.
    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        lastNoticeReasons.clear();
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        for (int guard = 0; guard < 5; ++guard) {
            GameEventStorage ges;
            ResponseContainer rc(0);
            const auto code = player->processGameCommand(command, rc, ges);
            int promptId = -1;
            for (const auto *item : ges.getGameEventList()) {
                const GameEvent &event = item->getGameEvent();
                if (event.HasExtension(Event_GameLogNotice::ext)) {
                    lastNoticeReasons.append(
                        QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
                }
                if (event.HasExtension(Event_PromptRequest::ext)) {
                    promptId = int(event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id());
                }
            }
            ges.sendToGame(game);
            if (code != Response::RespOk || promptId < 0) {
                return code;
            }
            command.Clear();
            auto *answer = command.MutableExtension(Command_PromptResponse::ext);
            answer->set_prompt_id(promptId);
            answer->add_option(0);
        }
        return Response::RespInternalError;
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// Casts by dragging the graveyard card onto the stack and returns it there.
    Server_Card *castFromGrave(Server_Player *player, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::GRAVE), {&move}, zone(player, ZoneNames::STACK), 0, 0),
                  Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    struct Paid
    {
        Response::ResponseCode code = Response::RespInternalError;
        Response_PayCost response;
        bool hasResponse = false;

        [[nodiscard]] bool paid() const
        {
            return hasResponse && response.paid();
        }
    };

    /// Pays for @p spell; @p alt chooses the alternative cost, and a payment left empty is taken from the pool.
    Paid pay(Server_Player *player, const Server_Card *spell, bool alt, int g = 0, int r = 0)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        if (g > 0 || r > 0) {
            cmd.mutable_payment()->set_g(g);
            cmd.mutable_payment()->set_r(r);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        Paid out;
        out.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            out.response = *re;
            out.hasResponse = true;
        }
        return out;
    }

    /// Answers the open prompt with @p options (none is a valid answer for an optional one).
    Response::ResponseCode answer(Server_Player *player, const QList<int> &options)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        EXPECT_NE(prompt, nullptr);
        if (!prompt) {
            return Response::RespContextError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        for (const int option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// The index of @p card among the open prompt's options, or -1.
    int optionOf(const Server_Card *card)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        if (!prompt) {
            return -1;
        }
        for (int i = 0; i < prompt->spec.options.size(); ++i) {
            if (prompt->spec.options[i].cardId == card->getId()) {
                return i;
            }
        }
        return -1;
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

    void addPool(Server_Player *player, const char *name, int n)
    {
        Server_Counter *c = counter(player, QString::fromLatin1(name));
        ASSERT_NE(c, nullptr);
        (void)c->setCount(c->getCount() + n);
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    /// Resolves @p name (put on the stack) aimed at @p target.
    void grantTo(Server_Player *player, const QString &name, Server_Card *target)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        aim(player, spell, target);
        ASSERT_EQ(resolve(player, spell), Response::RespOk);
    }

    rules::AltCastSpec::Kind graveyardKind(Server_Card *card, rules::AltCastSpec::Kind wanted)
    {
        return grantedGraveyardAltOf(game, server.library, card, wanted).kind;
    }
};

TEST(T8556GraveyardKeywordGrantSupport, PumpGrantingHarmonizeOrJumpStartIsSupported)
{
    auto pump = [](const QString &line) { return rules::checkAbilityLink(rules::ScriptAbility::parse(line)); };
    const QString base = "SP$ Pump | ValidTgts$ Instant.YouOwn | TgtZone$ Graveyard | PumpZone$ Graveyard | KW$ ";
    EXPECT_TRUE(pump(base + "Harmonize").isEmpty());
    EXPECT_TRUE(pump(base + "Harmonize:CardManaCost").isEmpty());
    EXPECT_TRUE(pump(base + "Jump-start").isEmpty());
    // Another graveyard keyword with no reader keeps its refusal.
    EXPECT_TRUE(pump(base + "Scavenge:2 R").contains(QStringLiteral("param:Pump.PumpZone")));
}

TEST_F(T8556JumpStartAndHarmonizeGrantedToATest, PumpGrantsHarmonizeWithTheCardsOwnCost)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Harmonizer", card);
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::Harmonize), rules::AltCastSpec::Harmonize);
    const QStringList keywords = grantedGraveyardKeywordsOf(game, server.library, card).keywords;
    EXPECT_TRUE(keywords.contains(QStringLiteral("Harmonize:3 G"))) << keywords.join(',').toStdString();

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::Harmonize), rules::AltCastSpec::None)
        << "undo takes the grant back";
    EXPECT_TRUE(game->getPlayBook().allCastKeywords().isEmpty());
}

TEST_F(T8556JumpStartAndHarmonizeGrantedToATest, GrantedHarmonizeTapsACreatureToReduceTheCostAndExilesTheSpell)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_TRUE(bear && card);
    grantTo(players[0], "Yard Harmonizer", card);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool(players[0], "g", 2);
    const Paid asked = pay(players[0], spell, true);
    EXPECT_FALSE(asked.paid());
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int bearOption = optionOf(bear);
    ASSERT_GE(bearOption, 0) << "the only untapped creature";
    ASSERT_EQ(answer(players[0], {bearOption}), Response::RespOk);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(pool(players[0], "g"), 0) << "{3 G} less the bear's power 2 is {1 G}, paid with two green mana";

    EXPECT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getTapped()) << "the undo untaps the creature with the rest of the cast";
    EXPECT_EQ(pool(players[0], "g"), 2);

    // Pay again without the tap: the whole Harmonize cost from the pool (declining the optional tap).
    addPool(players[0], "g", 2);
    const Paid second = pay(players[0], spell, true);
    EXPECT_FALSE(second.paid());
    ASSERT_EQ(answer(players[0], {}), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(card->getId()), nullptr)
        << "exiled, not put back into the graveyard";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(card->getId()), nullptr);
    EXPECT_TRUE(lastNoticeReasons.contains(QStringLiteral("harmonize"))) << lastNoticeReasons.join(',').toStdString();
}

TEST_F(T8556JumpStartAndHarmonizeGrantedToATest, APricedHarmonizeGrantReadsTheCardsOwnCost)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Priced Harmonizer", card);
    const QStringList keywords = grantedGraveyardKeywordsOf(game, server.library, card).keywords;
    EXPECT_TRUE(keywords.contains(QStringLiteral("Harmonize:3 G"))) << keywords.join(',').toStdString();
}

TEST_F(T8556JumpStartAndHarmonizeGrantedToATest, GrantedJumpStartDiscardsPricesAndExilesTheSpell)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_TRUE(bear && card);
    grantTo(players[0], "Yard Jumpstarter", card);
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::JumpStart), rules::AltCastSpec::JumpStart);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(graveyardKind(spell, rules::AltCastSpec::JumpStart), rules::AltCastSpec::JumpStart)
        << grantedGraveyardKeywordsOf(game, server.library, spell).keywords.join(',').toStdString();
    addPool(players[0], "g", 4);
    const Paid paid = pay(players[0], spell, false);
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    const int bearOption = optionOf(bear);
    ASSERT_GE(bearOption, 0) << "a card in hand pays the Jump-start discard";
    ASSERT_EQ(answer(players[0], {bearOption}), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(pool(players[0], "g"), 0);

    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::EXILE)) << "Jump-start exiles the spell";
    EXPECT_TRUE(lastNoticeReasons.contains(QStringLiteral("jump-start"))) << lastNoticeReasons.join(',').toStdString();

    // Undo the resolve, then the payment: the spell is back on the stack and the discarded card back in hand.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::STACK));
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(pool(players[0], "g"), 4);
}

TEST_F(T8556JumpStartAndHarmonizeGrantedToATest, AGrantedHarmonizeSpellSentToHandIsExiledInstead)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Harmonizer", card);
    Server_Card *spell = castFromGrave(players[0], card);
    ASSERT_NE(spell, nullptr);
    addPool(players[0], "g", 4);
    ASSERT_TRUE(pay(players[0], spell, false).paid());
    Server_Card *reprieve = put(players[0], "Test Reprieve", ZoneNames::STACK);
    ASSERT_NE(reprieve, nullptr);
    aim(players[0], reprieve, spell);
    ASSERT_EQ(resolve(players[0], reprieve), Response::RespOk);
    EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::EXILE))
        << "a graveyard cast is exiled instead of going anywhere else";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCard(card->getId()), nullptr);
}

TEST_F(T8556JumpStartAndHarmonizeGrantedToATest, TheGrantEndsAtEndOfTurn)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Jumpstarter", card);
    ASSERT_EQ(graveyardKind(card, rules::AltCastSpec::JumpStart), rules::AltCastSpec::JumpStart);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::JumpStart), rules::AltCastSpec::None);
}

TEST_F(T8556JumpStartAndHarmonizeGrantedToATest, TheGrantEndsWhenTheCardLeavesTheGraveyard)
{
    startGame();
    Server_Card *card = put(players[0], "Test Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    grantTo(players[0], "Yard Harmonizer", card);
    ASSERT_EQ(graveyardKind(card, rules::AltCastSpec::Harmonize), rules::AltCastSpec::Harmonize);
    for (const char *to : {ZoneNames::HAND, ZoneNames::GRAVE}) {
        const char *from = to == ZoneNames::HAND ? ZoneNames::GRAVE : ZoneNames::HAND;
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move}, zone(players[0], to), 0, 0),
                  Response::RespOk);
    }
    EXPECT_EQ(graveyardKind(card, rules::AltCastSpec::Harmonize), rules::AltCastSpec::None)
        << "it left and came back: a new object (CR 400.7)";
}

} // namespace
