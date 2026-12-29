/** @file train_t8_517_three_small_value_readers_test.cpp
 *  @brief t8-517: three small value readers. A hand's greatest mana value (Citystalker Connoisseur, Draconic
 *         Fealty, Intruder's Inquisition), a plain `Count$Valid` stat test against a named SVar (Evil's Thrall's
 *         `cmcGTY`), and `Count$ValidAll` for a static that reads your commanders wherever they are (Tangleweave
 *         Armor). Made-up cards in Forge syntax; the real cards' effect lines are checked through checkSupport.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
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
    // Citystalker Connoisseur: a nonland card with the greatest mana value among the cards of the target's hand.
    {"citystalker", "Name:Test Citystalker\nManaCost:3 B\nTypes:Sorcery\n"
                    "A:SP$ Discard | ValidTgts$ Opponent | NumCards$ 1 | DiscardValid$ Card.nonLand+cmcEQX | "
                    "Mode$ TgtChoose\n"
                    "SVar:X:Count$ValidHand Card.TargetedPlayerOwn$GreatestCardManaCost\n"},
    // Draconic Fealty: the same reader, no nonland filter.
    {"draconic", "Name:Test Draconic Fealty\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ Discard | ValidTgts$ Opponent | NumCards$ 1 | DiscardValid$ Card.cmcEQX | Mode$ TgtChoose\n"
                 "SVar:X:Count$ValidHand Card.TargetedPlayerOwn$GreatestCardManaCost\n"},
    // Intruder's Inquisition: the hand is the controller of the parent link's target.
    {"intruder", "Name:Test Intruder\nManaCost:B R\nTypes:Sorcery\n"
                 "A:SP$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 1 | SubAbility$ DBDiscard\n"
                 "SVar:DBDiscard:DB$ Discard | Defined$ ParentTargetedController | NumCards$ 1 | "
                 "DiscardValid$ Card.cmcEQX | Mode$ TgtChoose\n"
                 "SVar:X:Count$ValidHand Card.ControlledBy ParentTargetedController$GreatestCardManaCost\n"},
    // Evil's Thrall: the gate compares the target's mana value with a Villain you control.
    {"thrall", "Name:Test Thrall\nManaCost:2 R\nTypes:Sorcery\n"
               "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT | Untap$ True | AddKWs$ Haste | "
               "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ DBGainControl\n"
               "SVar:DBGainControl:DB$ GainControl | Defined$ Targeted | LoseControl$ UntilTheEndOfYourNextTurn | "
               "Untap$ True | AddKWs$ Haste | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
               "SVar:X:Count$Valid Villain.YouCtrl+cmcGTY\n"
               "SVar:Y:Targeted$CardManaCost\n"},
    // Tangleweave Armor: a static reads the greatest mana value among your commanders.
    {"tangleweave", "Name:Test Tangleweave\nManaCost:2 G G\nTypes:Artifact Equipment\nK:Equip:4\n"
                    "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ X | "
                    "AddToughness$ X\n"
                    "SVar:X:Count$ValidAll Card.IsCommander+YouOwn$GreatestCardManaCost\n"},
    {"two_drop", "Name:Test Two Drop\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"five_drop", "Name:Test Five Drop\nManaCost:4 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"one_drop", "Name:Test One Drop\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"},
    {"four_drop", "Name:Test Four Drop\nManaCost:3 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"six_drop", "Name:Test Six Drop\nManaCost:5 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"twin_a", "Name:Test Twin A\nManaCost:4 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"twin_b", "Name:Test Twin B\nManaCost:4 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"villain", "Name:Test Villain\nManaCost:4 R\nTypes:Creature Villain\nPT:2/2\n"},
    {"prey", "Name:Test Prey\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"cmd_three", "Name:Test Commander Three\nManaCost:2 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"cmd_five", "Name:Test Commander Five\nManaCost:4 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"cmd_seven", "Name:Test Commander Seven\nManaCost:6 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"cmd_four", "Name:Test Commander Four\nManaCost:3 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Citystalker", "Test Draconic Fealty", "Test Intruder", "Test Thrall",
                             "Test Tangleweave", "Test Two Drop", "Test Five Drop", "Test One Drop",
                             "Test Four Drop", "Test Six Drop", "Test Twin A", "Test Twin B", "Test Villain",
                             "Test Prey", "Test Commander Three", "Test Commander Five", "Test Commander Seven",
                             "Test Commander Four"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8517ThreeSmallValueReadersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};
    QStringList lastRefusalReasons;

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
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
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

    /// Moves @p card (anywhere) to @p to. A library card is addressed by position, another zone by card id.
    static Server_Card *moveTo(Server_Player *player, Server_Card *card, const char *to)
    {
        Server_CardZone *from = card->getZone();
        Server_CardZone *dest = zone(player, to);
        if (from == dest) {
            return card;
        }
        CardToMove move;
        move.set_card_id(from == zone(player, ZoneNames::DECK) ? from->getCards().indexOf(card) : card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, from, {&move}, dest, 0, 0), Response::RespOk);
        return dest->getCards().last();
    }

    /// The first card called @p name in the hand or library, moved to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(player, from)->getCards()) {
                if (card->getName() == name) {
                    return moveTo(player, card, to);
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Like put(), but the card is marked a commander first (the command zone only takes commanders).
    static Server_Card *putCommander(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(player, from)->getCards()) {
                if (card->getName() == name) {
                    card->setCommander(true);
                    return moveTo(player, card, to);
                }
            }
        }
        ADD_FAILURE() << "no commander " << name.toStdString();
        return nullptr;
    }

    /// Moves every card of @p player's hand back into their library.
    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            moveTo(player, hand->getCards().first(), ZoneNames::DECK);
        }
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        lastRefusalReasons.clear();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                lastRefusalReasons.append(
                    QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// Points @p source's arrow at @p to's player (no card target).
    Response::ResponseCode arrowAtPlayer(Server_Player *from, Server_Card *source, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        return send(from, command);
    }

    /// Points @p source's arrow at @p target, a card of @p to.
    Response::ResponseCode arrowAtCard(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    /// The pending question's responder picks the option that offers @p card.
    Response::ResponseCode answerWith(Server_Card *card)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            return Response::RespContextError;
        }
        int pick = -1;
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options.at(i).cardId == card->getId()) {
                pick = i;
                break;
            }
        }
        if (pick < 0) {
            return Response::RespContextError;
        }
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(pick);
        auto *responder = qobject_cast<Server_Player *>(game->getPlayers().value(pending->responderId));
        ResponseContainer rc2(0);
        GameEventStorage ges;
        const Response::ResponseCode code = responder->cmdPromptResponse(response, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *c : zone(player, zoneName)->getCards()) {
            if (c->getName() == name) {
                return true;
            }
        }
        return false;
    }

    /// Attaches @p equipment to @p host as a client's attach does, and checks the server sees the host relation.
    static void attach(Server_Card *equipment, Server_Card *host)
    {
        equipment->setParentCard(host);
        EXPECT_TRUE(host->getAttachedCards().contains(equipment));
    }
};

/// The reasons checkSupport gives a whole script, written inline.
QStringList scriptReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("no-face")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    for (const rules::KeywordSupport &keyword : support.keywordLines) {
        reasons.append(keyword.reasons);
    }
    return reasons;
}

// VALID-X: the discard filter `Card.nonLand+cmcEQX` is read when the X SVar is a greatest-mana-value count of the
// targeted player's hand.
TEST_F(T8517ThreeSmallValueReadersTest, SupportReadsTheGreatestManaValueOfAHand)
{
    for (const char *script :
         {"Name:Test Citystalker\nManaCost:3 B\nTypes:Sorcery\n"
          "A:SP$ Discard | ValidTgts$ Opponent | NumCards$ 1 | DiscardValid$ Card.nonLand+cmcEQX | Mode$ TgtChoose\n"
          "SVar:X:Count$ValidHand Card.TargetedPlayerOwn$GreatestCardManaCost\n",
          "Name:Test Draconic Fealty\nManaCost:B\nTypes:Sorcery\n"
          "A:SP$ Discard | ValidTgts$ Opponent | NumCards$ 1 | DiscardValid$ Card.cmcEQX | Mode$ TgtChoose\n"
          "SVar:X:Count$ValidHand Card.TargetedPlayerOwn$GreatestCardManaCost\n",
          "Name:Test Intruder\nManaCost:B R\nTypes:Sorcery\n"
          "A:SP$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 1 | SubAbility$ DBDiscard\n"
          "SVar:DBDiscard:DB$ Discard | Defined$ ParentTargetedController | NumCards$ 1 | "
          "DiscardValid$ Card.cmcEQX | Mode$ TgtChoose\n"
          "SVar:X:Count$ValidHand Card.ControlledBy ParentTargetedController$GreatestCardManaCost\n"}) {
        const QStringList reasons = scriptReasons(QString::fromLatin1(script));
        EXPECT_FALSE(reasons.contains(QStringLiteral("valid:cmcEQX"))) << reasons.join(QLatin1Char(',')).toStdString();
        EXPECT_FALSE(reasons.contains(QStringLiteral("count:ValidHand")))
            << reasons.join(QLatin1Char(',')).toStdString();
    }
}

// COUNT-SVAR: a plain `Count$Valid <selector>` reads a stat test that names an SVar (`cmcGTY` reads Y).
TEST_F(T8517ThreeSmallValueReadersTest, SupportReadsThePlainCountAgainstANamedSVar)
{
    const QStringList reasons = scriptReasons(
        QStringLiteral("Name:Test Thrall\nManaCost:2 R\nTypes:Sorcery\n"
                       "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT | Untap$ True | AddKWs$ Haste | "
                       "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ DBGainControl\n"
                       "SVar:DBGainControl:DB$ GainControl | Defined$ Targeted | "
                       "LoseControl$ UntilTheEndOfYourNextTurn | Untap$ True | AddKWs$ Haste | "
                       "ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
                       "SVar:X:Count$Valid Villain.YouCtrl+cmcGTY\n"
                       "SVar:Y:Targeted$CardManaCost\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:cmcGTY"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// VALID-ALL: a static reading the greatest mana value among your commanders reads ValidAll.
TEST_F(T8517ThreeSmallValueReadersTest, SupportReadsValidAllForAStatic)
{
    const QStringList reasons = scriptReasons(
        QStringLiteral("Name:Test Tangleweave\nManaCost:2 G G\nTypes:Artifact Equipment\nK:Equip:4\n"
                       "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ X | "
                       "AddToughness$ X\n"
                       "SVar:X:Count$ValidAll Card.IsCommander+YouOwn$GreatestCardManaCost\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("count:ValidAll"))) << reasons.join(QLatin1Char(',')).toStdString();
}

// The discard filter keeps the nonland word and reads the greatest mana value of the whole hand: a land is the
// greatest only when it really is (all cards have mana value 0).
TEST_F(T8517ThreeSmallValueReadersTest, CitystalkerDiscardsTheGreatestNonlandCard)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    emptyHand(them);
    ASSERT_NE(put(them, "Test Two Drop", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(them, "Forest", ZoneNames::HAND), nullptr);
    Server_Card *big = put(them, "Test Five Drop", ZoneNames::HAND);
    ASSERT_NE(big, nullptr);
    const int handBefore = zone(them, ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(me, "Test Citystalker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowAtPlayer(me, spell, them), Response::RespOk);

    ASSERT_EQ(resolveCmd(me, spell), Response::RespOk);
    EXPECT_EQ(zone(them, ZoneNames::HAND)->getCards().size(), handBefore - 1);
    EXPECT_TRUE(inZone(them, ZoneNames::GRAVE, "Test Five Drop")) << "the greatest mana value was discarded";
    EXPECT_TRUE(inZone(them, ZoneNames::HAND, "Test Two Drop"));
    EXPECT_TRUE(inZone(them, ZoneNames::HAND, "Forest"));
}

// Draconic Fealty reads the same hand with no nonland filter, and a hand of lands has a real greatest (0).
TEST_F(T8517ThreeSmallValueReadersTest, DraconicFealtyDiscardsTheGreatestCardAndReadsALandHand)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    emptyHand(them);
    ASSERT_NE(put(them, "Test One Drop", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(them, "Test Four Drop", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(me, "Test Draconic Fealty", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowAtPlayer(me, spell, them), Response::RespOk);
    ASSERT_EQ(resolveCmd(me, spell), Response::RespOk);
    EXPECT_TRUE(inZone(them, ZoneNames::GRAVE, "Test Four Drop"));
    EXPECT_TRUE(inZone(them, ZoneNames::HAND, "Test One Drop"));

    // A hand of lands only: the greatest mana value is 0, not unknown.
    emptyHand(them);
    ASSERT_NE(put(them, "Forest", ZoneNames::HAND), nullptr);
    Server_Card *second = put(me, "Test Draconic Fealty", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(arrowAtPlayer(me, second, them), Response::RespOk);
    ASSERT_EQ(resolveCmd(me, second), Response::RespOk);
    EXPECT_EQ(zone(them, ZoneNames::HAND)->getCards().size(), 0) << "the land was discarded (cmc 0 is the greatest)";
}

// Tied values: both cards are offered, and only the owner of the hand is asked.
TEST_F(T8517ThreeSmallValueReadersTest, TiedGreatestCardsAskTheHandsOwner)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    emptyHand(them);
    Server_Card *twinA = put(them, "Test Twin A", ZoneNames::HAND);
    ASSERT_NE(twinA, nullptr);
    ASSERT_NE(put(them, "Test Twin B", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(them, "Test Two Drop", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(me, "Test Draconic Fealty", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowAtPlayer(me, spell, them), Response::RespOk);

    ASSERT_EQ(resolveCmd(me, spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "two cards share the greatest mana value, so one is picked";
    EXPECT_EQ(pending->responderId, them->getPlayerId()) << "the hand's owner answers, nobody else sees it";
    ASSERT_EQ(answerWith(twinA), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(inZone(them, ZoneNames::GRAVE, "Test Twin A"));
    EXPECT_TRUE(inZone(them, ZoneNames::HAND, "Test Twin B")) << "only one card is discarded";
    EXPECT_TRUE(inZone(them, ZoneNames::HAND, "Test Two Drop"));
}

// An empty hand: the greatest is 0 and nothing matches, which is not a refusal.
TEST_F(T8517ThreeSmallValueReadersTest, AnEmptyHandDiscardsNothing)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    emptyHand(them);
    Server_Card *spell = put(me, "Test Draconic Fealty", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowAtPlayer(me, spell, them), Response::RespOk);
    const int graveBefore = zone(them, ZoneNames::GRAVE)->getCards().size();
    ASSERT_EQ(resolveCmd(me, spell), Response::RespOk);
    EXPECT_EQ(zone(them, ZoneNames::GRAVE)->getCards().size(), graveBefore);
}

// The parent target's controller names the hand, and the discard is one undoable unit.
TEST_F(T8517ThreeSmallValueReadersTest, IntruderInquisitionReadsTheParentTargetsController)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    emptyHand(them);
    ASSERT_NE(put(them, "Test Two Drop", ZoneNames::HAND), nullptr);
    Server_Card *big = put(them, "Test Six Drop", ZoneNames::HAND);
    ASSERT_NE(big, nullptr);
    Server_Card *prey = put(them, "Test Prey", ZoneNames::TABLE);
    ASSERT_NE(prey, nullptr);
    Server_Card *spell = put(me, "Test Intruder", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowAtCard(me, spell, them, prey), Response::RespOk);
    const int handBefore = zone(them, ZoneNames::HAND)->getCards().size();

    const Response::ResponseCode code = resolveCmd(me, spell);
    if (code != Response::RespOk) {
        QStringList gaps;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            gaps.append(gap.code + QLatin1Char(':') + gap.detail);
        }
        FAIL() << "resolve refused: " << lastRefusalReasons.join(QLatin1Char('|')).toStdString()
               << " gaps: " << gaps.join(QLatin1Char('|')).toStdString();
    }
    EXPECT_EQ(zone(them, ZoneNames::HAND)->getCards().size(), handBefore - 1);
    EXPECT_TRUE(inZone(them, ZoneNames::GRAVE, "Test Six Drop"));

    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_EQ(zone(them, ZoneNames::HAND)->getCards().size(), handBefore) << "the discard undoes as one unit";
    EXPECT_TRUE(inZone(them, ZoneNames::HAND, "Test Six Drop"));
}

// Evil's Thrall: Y is the target's mana value, so the Villain gate is 1 only for a greater Villain.
TEST_F(T8517ThreeSmallValueReadersTest, EvilsThrallComparesTheTargetManaValue)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$Valid Villain.YouCtrl+cmcGTY")},
                                          {QStringLiteral("Y"), QStringLiteral("Targeted$CardManaCost")}};
    const rules::CountExpr expr = rules::CountExpr::parseAmount(QStringLiteral("X"), svars);
    ASSERT_TRUE(expr.isSupported()) << expr.unsupported.join(QLatin1Char(',')).toStdString();

    rules::BoardView board;
    rules::CardFacts villain;
    villain.typesKnown = true;
    villain.types = {QStringLiteral("Creature"), QStringLiteral("Villain")};
    villain.cmcKnown = true;
    villain.cmc = 5;
    villain.youControl = true;
    board.battlefield = {villain};
    rules::CardFacts target;
    target.cmcKnown = true;
    target.cmc = 3;
    board.targetedCard = target;
    EXPECT_EQ(expr.evaluate(board), 1) << "Villain 5 is greater than the target's 3";
    target.cmc = 5;
    board.targetedCard = target;
    EXPECT_EQ(expr.evaluate(board), 0) << "equal mana value is not greater";
    target.cmc = 7;
    board.targetedCard = target;
    EXPECT_EQ(expr.evaluate(board), 0) << "a lower Villain is not greater";
}

// Evil's Thrall resolves and takes control of the target.
TEST_F(T8517ThreeSmallValueReadersTest, EvilsThrallTakesControl)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    Server_Card *prey = put(them, "Test Prey", ZoneNames::TABLE);
    ASSERT_NE(prey, nullptr);
    Server_Card *spell = put(me, "Test Thrall", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowAtCard(me, spell, them, prey), Response::RespOk);
    ASSERT_EQ(resolveCmd(me, spell), Response::RespOk);
    EXPECT_TRUE(zone(me, ZoneNames::TABLE)->getCards().contains(prey)) << "control was taken";
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(zone(them, ZoneNames::TABLE)->getCards().contains(prey)) << "undo gives it back";
}

// VALID-ALL: a commanders list stands in for an unlisted hand or library when the selector matches only commanders
// you own; without one the count stays unknown, never a low count.
TEST_F(T8517ThreeSmallValueReadersTest, ValidAllReadsTheCommandersList)
{
    const rules::CountExpr expr =
        rules::CountExpr::parseAmount(QStringLiteral("Count$ValidAll Card.IsCommander+YouOwn$GreatestCardManaCost"), {});
    ASSERT_TRUE(expr.isSupported());
    rules::BoardView board;
    board.commandKnown = true;
    board.exileKnown = true;
    rules::CardFacts commander;
    commander.commanderKnown = true;
    commander.isCommander = true;
    commander.ownerKnown = true;
    commander.youOwn = true;
    commander.cmcKnown = true;
    commander.cmc = 5;
    board.commandZone = {commander};
    EXPECT_EQ(expr.evaluate(board), std::nullopt) << "no commanders list: the hand and library are unlisted";
    board.ownedCommandersKnown = true;
    EXPECT_EQ(expr.evaluate(board), 5);
    commander.cmc = 9;
    board.ownedCommanders = {commander};
    EXPECT_EQ(expr.evaluate(board), 9);
}

// The static board lists a commander from every zone, so a ValidAll count limited to commanders you own reads them
// without a card-by-card hand or library.
TEST_F(T8517ThreeSmallValueReadersTest, TheStaticBoardListsCommandersFromEveryZone)
{
    startGame();
    Server_Player *me = players[0];
    ASSERT_NE(putCommander(me, "Test Commander Three", ZoneNames::TABLE), nullptr);
    ASSERT_NE(putCommander(me, "Test Commander Seven", ZoneNames::COMMAND), nullptr);
    ASSERT_NE(putCommander(me, "Test Commander Four", ZoneNames::HAND), nullptr);
    const rules::BoardView board = serverrules::buildBoard({players[0], players[1]}, server.library, me, nullptr, false);
    EXPECT_TRUE(board.ownedCommandersKnown);
    EXPECT_EQ(board.ownedCommanders.size(), 1) << "only the commander in the hand needs carrying";
    const rules::CountExpr expr =
        rules::CountExpr::parseAmount(QStringLiteral("Count$ValidAll Card.IsCommander+YouOwn$GreatestCardManaCost"), {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_EQ(expr.evaluate(board), 7);
}

// The X of Tangleweave's static is a count, and its affected set is the equipped creature.
TEST_F(T8517ThreeSmallValueReadersTest, TangleweaveStaticParsesXAsACount)
{
    const auto lookup = server.library.find(QStringLiteral("Test Tangleweave"));
    ASSERT_TRUE(lookup.script != nullptr);
    const rules::CardFace &face = lookup.script->faces[lookup.face < 0 ? 0 : lookup.face];
    ASSERT_FALSE(face.statics.isEmpty());
    const rules::PtStatic pt = rules::cachedPtStatic(face, face.statics.first());
    ASSERT_TRUE(pt.power.expr) << "AddPower$ X is a count, not a constant";
    EXPECT_TRUE(pt.toughness.expr);
    EXPECT_TRUE(pt.affected.unsupported.isEmpty()) << pt.affected.unsupported.join(QLatin1Char(',')).toStdString();
}

// Tangleweave Armor: a static reads the greatest mana value among your commanders, wherever they are.
TEST_F(T8517ThreeSmallValueReadersTest, TangleweaveArmorCountsCommandersInEveryZone)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *bear = put(me, "Test Prey", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *equipment = put(me, "Test Tangleweave", ZoneNames::TABLE);
    ASSERT_NE(equipment, nullptr);
    attach(equipment, bear);
    // A commander on the battlefield, one in the command zone and one in hand: the greatest is the 7 in the
    // command zone.
    ASSERT_NE(putCommander(me, "Test Commander Three", ZoneNames::TABLE), nullptr);
    ASSERT_NE(putCommander(me, "Test Commander Seven", ZoneNames::COMMAND), nullptr);
    ASSERT_NE(putCommander(me, "Test Commander Four", ZoneNames::HAND), nullptr);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    ges.sendToGame(game);
    EXPECT_EQ(bear->getPT(), QStringLiteral("9/9")) << "2/2 plus the greatest commander mana value (7)";
}

// Both partners in the command zone count; an opponent's commander does not.
TEST_F(T8517ThreeSmallValueReadersTest, TangleweaveArmorCountsBothPartners)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *them = players[1];
    Server_Card *bear = put(me, "Test Prey", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *equipment = put(me, "Test Tangleweave", ZoneNames::TABLE);
    ASSERT_NE(equipment, nullptr);
    attach(equipment, bear);
    ASSERT_NE(putCommander(me, "Test Commander Three", ZoneNames::COMMAND), nullptr);
    ASSERT_NE(putCommander(me, "Test Commander Five", ZoneNames::COMMAND), nullptr);
    ASSERT_NE(putCommander(them, "Test Commander Seven", ZoneNames::COMMAND), nullptr);
    GameEventStorage ges;
    game->recomputeStatics(ges);
    ges.sendToGame(game);
    EXPECT_EQ(bear->getPT(), QStringLiteral("7/7")) << "2/2 plus the greatest of your two partners (5)";
}

} // namespace
