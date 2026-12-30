/** @file t8_707_s1b_animate_imprinted_trigger_test.cpp
 *  @brief `Animate | Defined$ Imprinted | Duration$ Permanent | Triggers$ X` after a Token link that imprints its
 *         token: the token is granted a combat-damage trigger whose `Defined$ Remembered` reads the token's own
 *         remembered card (the one the cost exiled). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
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
    // Timothar's shape, made up: the baron's token remembers the exiled card, is imprinted on the baron and is
    // granted a combat-damage trigger that sacrifices it and returns the remembered card tapped.
    {"baron",
     "Name:Test Baron\nManaCost:3 B\nTypes:Creature Vampire\nPT:3/3\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other+!token+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigToken\n"
     "SVar:TrigToken:AB$ Token | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | TokenRemembered$ ExiledCards | "
     "TokenScript$ tok_goblin | ImprintTokens$ True | SubAbility$ DBAnimate\n"
     "SVar:DBAnimate:DB$ Animate | Defined$ Imprinted | Duration$ Permanent | Triggers$ CDTrigger\n"
     "SVar:CDTrigger:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
     "Execute$ TrigSac | TriggerZones$ Battlefield | TriggerDescription$ When this deals combat damage to a "
     "player, sacrifice it and return the exiled card.\n"
     "SVar:TrigSac:DB$ Sacrifice | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | Tapped$ True | "
     "GainControl$ True\n"},
    // Imprints a made token each time; a later resolve returns every token the permanent imprinted to its hand.
    {"hoarder",
     "Name:Test Hoarder\nManaCost:3\nTypes:Creature Vampire\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other+YouCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigToken\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ tok_goblin | ImprintTokens$ True\n"
     "A:AB$ Pump | Cost$ T | Defined$ Imprinted | NumAtt$ +1 | NumDef$ +1 | "
     "SpellDescription$ Imprinted tokens get +1/+1.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Baron", "main");
    deck.addCard("Test Hoarder", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QStringList reasonsOf(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
}

class AnimateImprintedTriggerTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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
        server.library.addTokenScript("tok_goblin", "Name:Goblin\nManaCost:no cost\nTypes:Creature Goblin\nPT:1/1\n");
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    int lifeOf(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Gives @p player one mana of each type in @p types (WUBRGC letters) and returns their counter ids.
    QList<int> giveMana(Server_Player *player, const QString &types)
    {
        QList<int> ids;
        for (const QChar type : types) {
            const int id = ManaTapper::counterIdFor(player, type);
            EXPECT_GE(id, 0);
            if (id >= 0) {
                EXPECT_TRUE(player->getCounters().value(id)->setCount(1));
                ids.append(id);
            }
        }
        return ids;
    }

    int manaOf(Server_Player *player, QChar type) const
    {
        const int id = ManaTapper::counterIdFor(player, type);
        return id < 0 ? 0 : player->getCounters().value(id)->getCount();
    }

    int count(Server_Player *p, const char *zoneName, const QString &name) const
    {
        int n = 0;
        for (const Server_Card *c : zone(p, zoneName)->getCards()) {
            n += c->getName() == name ? 1 : 0;
        }
        return n;
    }

    /// A card from the library or hand to @p to, outside any command (so nothing triggers off it).
    Server_Card *place(Server_Player *p, const QString &name, const char *to)
    {
        return put(p, name, to);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    /// Activates ability @p index of @p card and resolves the ability token it puts on the stack.
    Response::ResponseCode activateAndResolve(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        const Response::ResponseCode code = send(player, command);
        if (code != Response::RespOk) {
            return code;
        }
        return resolveCmd(player, zone(player, ZoneNames::STACK)->getCards().last());
    }

    Response::ResponseCode answer(const QList<int> &picks)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        for (int pick : picks) {
            response.add_option(pick);
        }
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Answers a number prompt (PickAmounts) with @p amount for its one option.
    Response::ResponseCode answerAmount(int amount)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_amount(amount);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Answers every question left with the first option (the picks of a cost paid through its own effect link).
    void finish()
    {
        for (int guard = 0; guard < 6 && game->getPendingResolve() != nullptr; ++guard) {
            ASSERT_EQ(answer({0}), Response::RespOk);
        }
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

    void undoOne()
    {
        Command_UndoResolve undo;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, ges), Response::RespOk);
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Server_Card *tokenOnTable() const
    {
        for (Server_Card *each : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (each->getName() == QLatin1String("Goblin")) {
                return each;
            }
        }
        return nullptr;
    }

    /// Declares @p token an attacker against player 1 and deals combat damage; returns the response.
    Response::ResponseCode attackAndDeal(Server_Card *token)
    {
        game->setActivePhase(kDeclareAttackers);
        ResponseContainer rc(0);
        Command_DeclareAttacker cmd;
        cmd.set_card_id(token->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage g1;
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, g1), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        EXPECT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
        Command_DealCombatDamage deal;
        GameEventStorage g4;
        const Response::ResponseCode code = players[0]->cmdDealCombatDamage(deal, rc, g4);
        g4.sendToGame(game);
        return code;
    }
};

} // namespace

/// Resolves the one offer and answers "pay" once; the imprint link is planned after the Token step, so the resolve
/// may still be open when this returns.
#define PAY_ONCE()                                                                                                     \
    do {                                                                                                               \
        ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);                                    \
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the cost is asked";                                          \
        ASSERT_EQ(answer({0}), Response::RespOk);                                                                      \
        finish();                                                                                                      \
        EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing is left open";                                       \
    } while (0)

#define BARON_AND_DEAD_BEAR()                                                                                          \
    startGame();                                                                                                       \
    Server_Card *baron = place(players[0], QStringLiteral("Test Baron"), ZoneNames::TABLE);                            \
    Server_Card *bear = place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);                              \
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);                        \
    ASSERT_EQ(offers(players[0]).size(), 1);                                                                           \
    (void)baron;

TEST_F(AnimateImprintedTriggerTest, ParserAcceptsTheChainOnlyWithAnImprintingTokenBeforeIt)
{
    const QString head = QStringLiteral("Name:Test\nTypes:Creature Vampire\nPT:1/1\n"
                                        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                        "ValidCard$ Creature.Other+YouCtrl | TriggerZones$ Battlefield | "
                                        "Execute$ TrigToken\n");
    const QString tail = QStringLiteral("SVar:DBAnimate:DB$ Animate | Defined$ Imprinted | Duration$ Permanent | "
                                        "Triggers$ CDTrigger\n"
                                        "SVar:CDTrigger:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ "
                                        "Player | CombatDamage$ True | Execute$ TrigSac | TriggerZones$ Battlefield\n"
                                        "SVar:TrigSac:DB$ Sacrifice | SubAbility$ DBReturn\n"
                                        "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | "
                                        "Destination$ Battlefield | Tapped$ True | GainControl$ True\n");
    const QString token = QStringLiteral("SVar:TrigToken:AB$ Token | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | "
                                         "TokenRemembered$ ExiledCards | TokenScript$ tok_goblin | ");
    EXPECT_EQ(reasonsOf(head + token + QStringLiteral("ImprintTokens$ True | SubAbility$ DBAnimate\n") + tail),
              QStringList());
    // No imprint: the Animate would act on nothing, or on something the source kept earlier.
    EXPECT_TRUE(reasonsOf(head + token + QStringLiteral("SubAbility$ DBAnimate\n") + tail)
                    .contains(QStringLiteral("trigger:remembered")));
    // Animating something other than the imprinted tokens does not reach the token's own memory.
    QString other = tail;
    other.replace(QStringLiteral("Defined$ Imprinted"), QStringLiteral("Defined$ Self"));
    EXPECT_TRUE(reasonsOf(head + token + QStringLiteral("ImprintTokens$ True | SubAbility$ DBAnimate\n") + other)
                    .contains(QStringLiteral("trigger:remembered")));
}

TEST_F(AnimateImprintedTriggerTest, TheTokenIsGrantedATriggerThatReadsItsOwnRememberedCard)
{
    BARON_AND_DEAD_BEAR()
    PAY_ONCE();
    Server_Card *token = tokenOnTable();
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(attackAndDeal(token), Response::RespOk);
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1) << "the granted trigger is offered";
    EXPECT_EQ(mine[0]->getOfferedTriggerSource(), token);
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    finish();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 0) << "the token is sacrificed";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 0);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 1) << "the exiled card returns";
    for (Server_Card *each : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (each->getName() == QLatin1String("Test Bear")) {
            EXPECT_TRUE(each->getTapped());
        }
    }
    undoOne();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 1) << "sacrifice and return undo as one";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 0);
}

TEST_F(AnimateImprintedTriggerTest, UndoingTheResolveTakesTheGrantBackWithTheToken)
{
    BARON_AND_DEAD_BEAR()
    PAY_ONCE();
    undoOne();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, QStringLiteral("Test Bear")), 1);
}

TEST_F(AnimateImprintedTriggerTest, ASecondResolveDoesNotGrantTheEarlierTokenTheTriggerAgain)
{
    BARON_AND_DEAD_BEAR()
    PAY_ONCE();
    Server_Card *first = tokenOnTable();
    ASSERT_NE(first, nullptr);
    Server_Card *bear2 = place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], bear2, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    PAY_ONCE();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 2);
    ASSERT_EQ(attackAndDeal(first), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "the earlier token's trigger is offered once, not once per resolve";
}

// #4395: the second resolve's Animate acts only on the token it made; each token returns its own exiled card.
TEST_F(AnimateImprintedTriggerTest, EachResolveGrantsOnlyItsOwnTokenTheTrigger)
{
    BARON_AND_DEAD_BEAR()
    PAY_ONCE();
    Server_Card *first = tokenOnTable();
    ASSERT_NE(first, nullptr);
    Server_Card *bear2 = place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_EQ(moveCmd(players[0], bear2, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    PAY_ONCE();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 2);
    Server_Card *second = nullptr;
    for (Server_Card *each : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (each->getName() == QLatin1String("Goblin") && each != first) {
            second = each;
        }
    }
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(baron->getImprintedCards().size(), 2) << "the permanent still keeps both tokens";

    ASSERT_EQ(attackAndDeal(first), Response::RespOk);
    QList<Server_Card *> firstTriggers = offers(players[0]);
    ASSERT_EQ(firstTriggers.size(), 1) << "the first token has the granted trigger once";
    EXPECT_EQ(firstTriggers[0]->getOfferedTriggerSource(), first);
    ASSERT_EQ(resolveCmd(players[0], firstTriggers[0]), Response::RespOk);
    finish();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 1) << "its own card returns";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 1);

    // Advance to player 0's next turn so the second token can attack in a fresh combat.
    for (int i = 0; i < 3; ++i) {
        game->nextTurn();
    }
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    ASSERT_EQ(attackAndDeal(second), Response::RespOk);
    QList<Server_Card *> secondTriggers = offers(players[0]);
    ASSERT_EQ(secondTriggers.size(), 1) << "the second token got the granted trigger once";
    EXPECT_EQ(secondTriggers[0]->getOfferedTriggerSource(), second);
    ASSERT_EQ(resolveCmd(players[0], secondTriggers[0]), Response::RespOk);
    finish();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Goblin")), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 2) << "both killed cards returned";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear")), 0);
}

// #4395: a later resolve that asks for every imprinted card still gets the permanent's full set.
TEST_F(AnimateImprintedTriggerTest, ALaterResolveStillSeesEveryTokenThePermanentImprinted)
{
    startGame();
    Server_Card *hoarder = place(players[0], QStringLiteral("Test Hoarder"), ZoneNames::TABLE);
    ASSERT_NE(hoarder, nullptr);
    for (int i = 0; i < 2; ++i) {
        Server_Card *bear = place(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
        ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
        ASSERT_EQ(offers(players[0]).size(), 1);
        ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
        finish();
    }
    QList<Server_Card *> goblins;
    for (Server_Card *each : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (each->getName() == QLatin1String("Goblin")) {
            goblins.append(each);
        }
    }
    ASSERT_EQ(goblins.size(), 2);
    for (Server_Card *goblin : goblins) {
        EXPECT_EQ(goblin->getPT(), QStringLiteral("1/1"));
    }
    ASSERT_EQ(activateAndResolve(players[0], hoarder), Response::RespOk);
    finish();
    for (Server_Card *goblin : goblins) {
        EXPECT_EQ(goblin->getPT(), QStringLiteral("2/2")) << "the later resolve read the permanent's full imprinted set";
    }
}
