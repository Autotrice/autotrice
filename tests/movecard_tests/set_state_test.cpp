/** @file set_state_test.cpp
 *  @brief Tests for SetState Transform and Flip (XFORM-S1b): support check, triggered self-transform,
 *         targeted transform, one-way flip, refusals and undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_exile_links.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// The RNG_Abstract *rng global comes from the grouped movecard test binary, not from this file.
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"turner", "Name:Test Turner\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigTransform | TriggerDescription$ When this enters, transform it.\n"
               "SVar:TrigTransform:DB$ SetState | Defined$ Self | Mode$ Transform\n"
               "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Turned\nTypes:Creature Werewolf\nPT:3/3\n"},
    {"chainzap", "Name:Test Chain Zap\nManaCost:1 U\nTypes:Instant\n"
                 "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBTurn\n"
                 "SVar:DBTurn:DB$ SetState | Defined$ Targeted | Mode$ Transform\n"},
    {"zap",
     "Name:Test Turn Spell\nManaCost:1 U\nTypes:Instant\nA:SP$ SetState | ValidTgts$ Creature | Mode$ Transform\n"},
    {"flipspell",
     "Name:Test Flip Spell\nManaCost:1 U\nTypes:Instant\nA:SP$ SetState | ValidTgts$ Creature | Mode$ Flip\n"},
    {"faceup",
     "Name:Test Face Up Spell\nManaCost:1 U\nTypes:Instant\nA:SP$ SetState | ValidTgts$ Creature | Mode$ TurnFaceUp\n"},
    {"facedown", "Name:Test Face Down Spell\nManaCost:1 U\nTypes:Instant\nA:SP$ SetState | ValidTgts$ Creature | Mode$ "
                 "TurnFaceDown\n"},
    {"adventurer", "Name:Test Adventurer\nManaCost:1 R\nTypes:Creature Human\nPT:2/2\n"
                   "AlternateMode:Adventure\n\nALTERNATE\n\nName:Test Stomp\nManaCost:R\nTypes:Instant Adventure\n"},
    {"cond", "Name:Test Cond Spell\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ SetState | ValidTgts$ Creature | Mode$ Transform | ConditionPresent$ Card.YouCtrl\n"},
    {"gated", "Name:Test Gated Turn\nManaCost:1 G\nTypes:Instant\n"
              "A:SP$ SetState | ValidTgts$ Creature | Mode$ Transform | ConditionCheckSVar$ X | "
              "ConditionSVarCompare$ GE2\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"villager", "Name:Test Villager\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                 "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Wolf\nTypes:Creature Werewolf\nPT:3/3\n"},
    {"modalhero", "Name:Test Masked Hero\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                  "AlternateMode:Modal\n\nALTERNATE\n\nName:Test Unmasked Hero\nManaCost:2 G\n"
                  "Types:Creature Spider\nPT:3/3\n"},
    {"modalsorcery", "Name:Test Masked Sorcerer\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                     "AlternateMode:Modal\n\nALTERNATE\n\nName:Test Unmasked Sorcery\nManaCost:2 G\n"
                     "Types:Sorcery\n"},
    {"kamigawa", "Name:Test Budoka\nManaCost:1 G\nTypes:Creature Human Monk\nPT:1/1\n"
                 "AlternateMode:Flip\n\nALTERNATE\n\nName:Test Budoka Awake\nTypes:Creature Spirit\nPT:3/3\n"},
    {"massturn", "Name:Test Mass Turn\nManaCost:1 G\nTypes:Instant\n"
                 "A:SP$ SetState | Defined$ Valid Creature.Human | Mode$ Transform\n"},
    {"incturn", "Name:Test Incubator Turn\nManaCost:1 G\nTypes:Instant\n"
                "A:SP$ SetState | Defined$ Valid Incubator.token+YouCtrl | Mode$ Transform\n"},
    {"inczap", "Name:Test Incubator Zap\nManaCost:1 G\nTypes:Instant\n"
               "A:SP$ SetState | ValidTgts$ Incubator.token+YouCtrl | Mode$ Transform | SubAbility$ DBDouble\n"
               "SVar:DBDouble:DB$ MultiplyCounter | Defined$ Targeted | CounterType$ P1P1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"meldleft", "Name:Test Meld Left\nManaCost:3\nTypes:Creature Angel\nPT:4/3\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                 "Execute$ TrigMeld | TriggerDescription$ When this enters, meld.\n"
                 "SVar:TrigMeld:DB$ Meld | Name$ Test Melded | Primary$ Test Meld Left | Secondary$ Test Meld Right\n"
                 "AlternateMode:Meld\n\nALTERNATE\n\nName:Test Melded\nTypes:Creature Eldrazi Angel\nPT:9/10\n"},
    {"meldright", "Name:Test Meld Right\nManaCost:4\nTypes:Creature Angel\nPT:5/7\n"
                  "AlternateMode:Meld\n\nALTERNATE\n\nName:Test Melded\nTypes:Creature Eldrazi Angel\nPT:9/10\n"},
    {"meldodd",
     "Name:Test Odd Half\nManaCost:2\nTypes:Creature\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigMeld\n"
     "SVar:TrigMeld:DB$ Meld | Name$ Test Melded | Primary$ Test Odd Half | Secondary$ Test Meld Right\n"},
    {"meldnoface",
     "Name:Test Faceless Half\nManaCost:2\nTypes:Creature\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigMeld\n"
     "SVar:TrigMeld:DB$ Meld | Name$ Test Melded | Primary$ Test Faceless Half | Secondary$ Test Meld Right\n"
     "AlternateMode:Meld\n\nALTERNATE\n\nName:Test Other Face\nTypes:Creature\nPT:1/1\n"},
    // A meld pair modelled on the real one: the front half names its partner and the melded back face.
    {"gisela",
     "Name:Test Creature Alpha\nManaCost:2 W W\nTypes:Legendary Creature Angel Horror\nPT:4/3\nK:Flying\n"
     "K:First Strike\nK:Lifelink\n"
     "T:Mode$ Phase | Phase$ End of Turn | IsPresent$ Card.Self+YouCtrl+YouOwn | IsPresent2$ "
     "Creature.YouCtrl+YouOwn+namedTest Creature Charlie | ValidPlayer$ You | Execute$ Meld | TriggerZones$ "
     "Battlefield | TriggerDescription$ At the beginning of your end step, if you both own and control CARDNAME and a "
     "creature named Test Creature Charlie, exile them, then meld them into Test Creature Bravo.\n"
     "SVar:Meld:DB$ Meld | Name$ Test Creature Bravo | Primary$ Test Creature Alpha | Secondary$ Test Creature "
     "Charlie\n"
     "DeckHints:Name$Test Creature Charlie\nMeldPair:Test Creature Charlie\nAlternateMode:Meld\n"
     "Oracle:\n\nALTERNATE\n\n"
     "Name:Test Creature Bravo\nManaCost:no cost\nTypes:Legendary Creature Eldrazi Angel\nPT:9/10\n"
     "K:Flying\nK:First Strike\nK:Vigilance\nK:Lifelink\n"
     "S:Mode$ CantBeCast | ValidCard$ Card.cmcLE3 | Caster$ Opponent | Description$ Your opponents can't cast spells "
     "with mana value 3 or less.\n"
     "Oracle:\n"},
    {"bruna",
     "Name:Test Creature Charlie\nManaCost:5 W W\nTypes:Legendary Creature Angel Horror\nPT:5/7\nK:Flying\n"
     "K:Vigilance\n"
     "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigChange | OptionalDecider$ You | TriggerDescription$ When "
     "you cast CARDNAME, you may return target Angel or Human creature card from your graveyard to the battlefield.\n"
     "SVar:TrigChange:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ "
     "Creature.Angel+YouCtrl,Creature.Human+YouCtrl\n"
     "DeckHints:Name$Test Creature Alpha & Type$Human|Angel\nMeldPair:Test Creature Alpha\n"
     "AlternateMode:Meld\nOracle:\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Turner",        "Test Turn Spell",      "Test Chain Zap",       "Test Flip Spell",
                             "Test Face Up Spell", "Test Face Down Spell", "Test Adventurer",      "Test Cond Spell",
                             "Test Gated Turn",    "Test Mass Turn",       "Test Incubator Turn",  "Test Incubator Zap",
                             "Test Masked Hero",   "Test Masked Sorcerer", "Test Villager",        "Test Budoka",
                             "Test Bear",          "Test Meld Left",       "Test Meld Right",      "Test Odd Half",
                             "Test Faceless Half", "Test Creature Alpha",  "Test Creature Charlie"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SetStateTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        // A double-faced token script (an Incubator token): "transform all Incubator tokens" turns it over.
        server.library.addTokenScript("c_0_0_incubator",
                                      "Name:Incubator Token\nManaCost:no cost\nTypes:Artifact Incubator\n"
                                      "A:AB$ SetState | Cost$ 2 | Mode$ Transform | SpellDescription$ Transform this "
                                      "token.\nAlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Phyrexian "
                                      "Token\nManaCost:no cost\nTypes:Artifact Creature Phyrexian\nPT:0/0\n");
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

TEST_F(SetStateTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ SetState | Defined$ Self | Mode$ Transform")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ SetState | ValidTgts$ Creature | Mode$ Flip")), QStringList{});
    // Everything else stays manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ SetState | Defined$ Self | Mode$ TurnFaceUp")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ SetState | Defined$ Self | Mode$ Unspecialize")).isEmpty());
    // MELD: the pair is read by SetStateSpec (the meld itself is still resolved by hand).
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Meld | Name$ A | Primary$ B | Secondary$ C")).isEmpty());
    // TARGETS-NONE-2: Defined$ forms the shared resolver reads.
    for (const char *form : {"Targeted", "ParentTarget", "Enchanted", "Equipped", "Remembered"}) {
        EXPECT_EQ(checkAbilityLink(
                      ScriptAbility::parse(QStringLiteral("DB$ SetState | Defined$ %1 | Mode$ Transform").arg(form))),
                  QStringList{})
            << form;
    }
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ SetState | Defined$ TriggeredCard | Mode$ Transform")).isEmpty());
    // CONDITION-GATE (#443) measures a battlefield ConditionPresent$; a gate on another zone stays manual.
    // A ConditionPresent$ gate on another zone is measured since H8 (#1514).
    EXPECT_TRUE(
        checkAbilityLink(
            ScriptAbility::parse("DB$ SetState | Mode$ Transform | ConditionPresent$ Card | ConditionZone$ Graveyard"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ SetState | ValidTgts$ Player | Mode$ Transform")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ SetState | Defined$ Self | Mode$ Transform | Bogus$ 1")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("SetState")), nullptr);
}

TEST_F(SetStateTest, ATriggerTransformsItsOwnSourceAndUndoRestoresTheFace)
{
    startGame();
    Server_Card *turner = enter(players[0], "Test Turner");
    ASSERT_NE(turner, nullptr);
    EXPECT_EQ(turner->getActiveFace(), QString());
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(turner->getActiveFace(), "Test Turned");
    // Turning it by hand meanwhile makes undo refuse.
    turner->setActiveFace("Test Turner");
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    turner->setActiveFace("Test Turned");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(turner->getActiveFace(), QString());
}

TEST_F(SetStateTest, ATargetedTransformTurnsTheOtherFaceAndBack)
{
    startGame();
    Server_Card *villager = put(players[1], "Test Villager", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Turn Spell", villager), Response::RespOk);
    EXPECT_EQ(villager->getActiveFace(), "Test Wolf");
    ASSERT_EQ(castAt(players[0], "Test Turn Spell", villager), Response::RespOk);
    EXPECT_EQ(villager->getActiveFace(), "Test Villager"); // the front face, by name
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(villager->getActiveFace(), "Test Wolf");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(villager->getActiveFace(), QString());
}

TEST_F(SetStateTest, ATargetedTransformTurnsAModalDoubleFacedCardAndBack)
{
    startGame();
    Server_Card *hero = put(players[1], "Test Masked Hero", ZoneNames::TABLE);
    ASSERT_NE(hero, nullptr);
    ASSERT_EQ(castAt(players[0], "Test Turn Spell", hero), Response::RespOk);
    EXPECT_EQ(hero->getActiveFace(), "Test Unmasked Hero");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(hero->getActiveFace(), QString());
}

TEST_F(SetStateTest, ATransformDoesNothingWhenTheOtherFaceIsAnInstantOrSorcery)
{
    startGame();
    Server_Card *sorcerer = put(players[1], "Test Masked Sorcerer", ZoneNames::TABLE);
    ASSERT_NE(sorcerer, nullptr);
    ASSERT_EQ(castAt(players[0], "Test Turn Spell", sorcerer), Response::RespOk);
    EXPECT_EQ(sorcerer->getActiveFace(), QString());
}

TEST_F(SetStateTest, ATurnFaceDownOnAnAdventureCreatureIsStillRefused)
{
    startGame();
    Server_Card *adventurer = put(players[1], "Test Adventurer", ZoneNames::TABLE);
    ASSERT_NE(adventurer, nullptr);
    ASSERT_EQ(castAt(players[0], "Test Face Down Spell", adventurer), Response::RespContextError);
    EXPECT_FALSE(adventurer->getFaceDown());
}

TEST_F(SetStateTest, AMassTransformSkipsAModalCardWithASorceryBackFace)
{
    startGame();
    Server_Card *villager = put(players[0], "Test Villager", ZoneNames::TABLE);
    Server_Card *sorcerer = put(players[0], "Test Masked Sorcerer", ZoneNames::TABLE);
    ASSERT_NE(villager, nullptr);
    ASSERT_NE(sorcerer, nullptr);
    Server_Card *spell = put(players[0], "Test Mass Turn", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(villager->getActiveFace(), "Test Wolf");
    EXPECT_EQ(sorcerer->getActiveFace(), QString());
}

TEST_F(SetStateTest, AFlipTurnsOnlyOneWay)
{
    startGame();
    Server_Card *budoka = put(players[1], "Test Budoka", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Flip Spell", budoka), Response::RespOk);
    EXPECT_EQ(budoka->getActiveFace(), "Test Budoka Awake");
    ASSERT_EQ(castAt(players[0], "Test Flip Spell", budoka), Response::RespOk);
    EXPECT_EQ(budoka->getActiveFace(), "Test Budoka Awake"); // a flipped card stays flipped
}

TEST_F(SetStateTest, RefusalsChangeNothing)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(castAt(players[0], "Test Turn Spell", bear), Response::RespContextError); // single-faced
    EXPECT_EQ(bear->getActiveFace(), QString());

    Server_Card *villager = put(players[1], "Test Villager", ZoneNames::TABLE);
    villager->setFaceDown(true);
    EXPECT_EQ(castAt(players[0], "Test Turn Spell", villager), Response::RespContextError);
    villager->setFaceDown(false);
    EXPECT_EQ(castAt(players[0], "Test Flip Spell", villager), Response::RespContextError); // transform card, flip mode
    EXPECT_EQ(castAt(players[0], "Test Face Up Spell", villager),
              Response::RespContextError); // a face-up villager: nothing to turn up
    EXPECT_EQ(castAt(players[0], "Test Cond Spell", villager), Response::RespContextError);
    EXPECT_EQ(villager->getActiveFace(), QString());
}

TEST_F(SetStateTest, ADefinedTargetedTransformTurnsTheEarlierLinksTargetAndUndoRestores)
{
    startGame();
    Server_Card *villager = put(players[1], "Test Villager", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Chain Zap", villager), Response::RespOk);
    EXPECT_EQ(villager->getActiveFace(), "Test Wolf");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_NE(villager->getActiveFace(), "Test Wolf");
}

TEST_F(SetStateTest, AValidSelectorSetSkipsTokensFaceDownAndScriptlessPermanents)
{
    startGame();
    // A lone matching token is skipped (CR 701.28c), not a refusal of the whole effect.
    Server_Card *lone = put(players[1], "Test Villager", ZoneNames::TABLE);
    lone->setDestroyOnZoneChange(true);
    Server_Card *spell = put(players[0], "Test Mass Turn", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(lone->getActiveFace(), QString());

    // Among several matches, the token and the face-down permanent are skipped and the real one turns.
    Server_Card *token = put(players[1], "Test Villager", ZoneNames::TABLE);
    token->setDestroyOnZoneChange(true);
    Server_Card *down = put(players[1], "Test Villager", ZoneNames::TABLE);
    down->setFaceDown(true);
    Server_Card *real = put(players[1], "Test Villager", ZoneNames::TABLE);
    spell = put(players[0], "Test Mass Turn", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(real->getActiveFace(), "Test Wolf");
    EXPECT_EQ(token->getActiveFace(), QString());
    EXPECT_EQ(down->getActiveFace(), QString());
}

TEST_F(SetStateTest, AValidSelectorSetTransformsATokenMadeFromADoubleFacedTokenScript)
{
    startGame();
    Server_Card *own = put(players[0], "Test Villager", ZoneNames::TABLE);
    own->setDestroyOnZoneChange(true);
    own->setTokenScript(QStringLiteral("c_0_0_incubator"));
    const auto ownTypes = [&] { return serverrules::factsOf(server.library, own, true).types; };
    EXPECT_TRUE(ownTypes().contains("Incubator"));
    EXPECT_FALSE(ownTypes().contains("Creature"));
    Server_Card *spell = put(players[0], "Test Incubator Turn", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(own->getActiveFace(), "Phyrexian Token");
    // The rules engine reads the face it was turned to: an Artifact Creature Phyrexian, no longer an Incubator.
    EXPECT_TRUE(ownTypes().contains("Creature"));
    EXPECT_TRUE(ownTypes().contains("Phyrexian"));
    EXPECT_FALSE(ownTypes().contains("Incubator"));

    // A second mass transform leaves it alone: it no longer matches Incubator.token.
    spell = put(players[0], "Test Incubator Turn", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(own->getActiveFace(), "Phyrexian Token");
}

TEST_F(SetStateTest, ATargetedTransformOfAnIncubatorTokenTurnsItAndDoublesItsCounters)
{
    startGame();
    Server_Card *own = put(players[0], "Test Villager", ZoneNames::TABLE);
    own->setDestroyOnZoneChange(true);
    own->setTokenScript(QStringLiteral("c_0_0_incubator"));
    ASSERT_TRUE(own->setCounterByType(QStringLiteral("+1/+1"), 2));
    ASSERT_EQ(castAt(players[0], "Test Incubator Zap", own), Response::RespOk);
    EXPECT_EQ(own->getActiveFace(), "Phyrexian Token");
    EXPECT_EQ(own->getCounter(own->counterIdForType(QStringLiteral("+1/+1"))), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(own->getActiveFace(), QString());
    EXPECT_EQ(own->getCounter(own->counterIdForType(QStringLiteral("+1/+1"))), 2);
}

TEST_F(SetStateTest, ACountGateRunsOrSkipsTheTransform)
{
    startGame();
    Server_Card *villager = put(players[0], "Test Villager", ZoneNames::TABLE);
    EXPECT_EQ(castAt(players[0], "Test Gated Turn", villager), Response::RespOk);
    EXPECT_NE(villager->getActiveFace(), "Test Wolf"); // one creature: the gate fails
    put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(castAt(players[0], "Test Gated Turn", villager), Response::RespOk);
    EXPECT_EQ(villager->getActiveFace(), "Test Wolf");
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_NE(villager->getActiveFace(), "Test Wolf");
}

TEST_F(SetStateTest, ACountGateStandsOnlyWhereEarlierLinksCannotChangeIt)
{
    const auto reasons = [](const char *first, const char *count) {
        rules::CardFace face;
        face.svars.insert(QStringLiteral("Turn"),
                          QStringLiteral("DB$ SetState | Mode$ Transform | ConditionCheckSVar$ X"));
        face.svars.insert(QStringLiteral("X"), QString::fromLatin1(count));
        return rules::checkAbilityChain(face, rules::ScriptAbility::parse(QString::fromLatin1(first)));
    };
    const char *token = "AB$ Token | Cost$ T | TokenScript$ g_1_1_snake | SubAbility$ Turn";
    const char *draw = "AB$ Draw | Cost$ T | SubAbility$ Turn";
    EXPECT_EQ(reasons(token, "Count$Valid Creature.YouCtrl"), QStringList{});
    // F1-3: the resolver reads the count again when the step runs, so a draw before it no longer matters.
    EXPECT_EQ(reasons(draw, "Count$ValidHand Card.YouOwn"), QStringList{});
    EXPECT_EQ(reasons(draw, "Count$Valid Creature.YouCtrl"), QStringList{});
}

TEST_F(SetStateTest, AMeldExilesTheOtherHalfAndShowsTheMeldFace)
{
    startGame();
    Server_Card *left = enter(players[0], "Test Meld Left");
    Server_Card *right = enter(players[0], "Test Meld Right");
    ASSERT_NE(left, nullptr);
    ASSERT_NE(right, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(left->getActiveFace(), "Test Melded");
    EXPECT_EQ(right->getZone()->getName(), ZoneNames::EXILE);
    // CR 712.4: the melded permanent has the meld face's characteristics.
    int power = 0;
    int toughness = 0;
    ASSERT_TRUE(serverrules::basePtOf(server.library, left, power, toughness));
    EXPECT_EQ(power, 9);
    EXPECT_EQ(toughness, 10);
    // The source is what exiled the other half (the meld face's Defined$ ExiledWith reads it).
    bool linked = false;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        linked = linked || (entry.exiledWith && entry.sourceCard == left && entry.remembered.size() == 1 &&
                            entry.remembered.first().card == right);
    }
    EXPECT_TRUE(linked);
    // One undo unit: the front face and the exiled half come back together.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(left->getActiveFace(), QString());
    EXPECT_EQ(right->getZone()->getName(), ZoneNames::TABLE);
    for (const EffectStatic &entry : game->getEffectStatics()) {
        EXPECT_FALSE(entry.exiledWith);
    }
}

TEST_F(SetStateTest, AMeldWithoutBothHalvesIsRefused)
{
    startGame();
    Server_Card *left = enter(players[0], "Test Meld Left");
    ASSERT_NE(left, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(resolve(players[0], offer), Response::RespContextError);
    EXPECT_EQ(left->getActiveFace(), QString());
}

TEST_F(SetStateTest, AMeldHalfControlledByAnotherPlayerIsRefused)
{
    startGame();
    Server_Card *left = enter(players[0], "Test Meld Left");
    Server_Card *right = enter(players[1], "Test Meld Right");
    ASSERT_NE(left, nullptr);
    ASSERT_NE(right, nullptr);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(resolve(players[0], offer), Response::RespContextError);
    EXPECT_EQ(left->getActiveFace(), QString());
    EXPECT_EQ(right->getZone()->getName(), ZoneNames::TABLE);
}

TEST_F(SetStateTest, AMeldWithoutAMeldLayoutIsRefused)
{
    startGame();
    Server_Card *odd = enter(players[0], "Test Odd Half");
    ASSERT_NE(odd, nullptr);
    enter(players[0], "Test Meld Right");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(resolve(players[0], offer), Response::RespContextError);
    EXPECT_EQ(odd->getActiveFace(), QString());
}

TEST_F(SetStateTest, AMeldWithoutTheMeldFaceOnTheSourceIsRefused)
{
    startGame();
    Server_Card *faceless = enter(players[0], "Test Faceless Half");
    ASSERT_NE(faceless, nullptr);
    enter(players[0], "Test Meld Right");
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(resolve(players[0], offer), Response::RespContextError);
    EXPECT_EQ(faceless->getActiveFace(), QString());
}

/// The real pair: Gisela's end step trigger melds her and Bruna into Brisela.
class MeldPairTest : public SetStateTest
{
protected:
    static constexpr int kEndStep = 10;

    /// Puts Gisela and Bruna onto players[0]'s battlefield, taps Gisela, and melds them at the end step.
    void meld()
    {
        startGame();
        gisela = enter(players[0], "Test Creature Alpha");
        bruna = enter(players[0], "Test Creature Charlie");
        ASSERT_NE(gisela, nullptr);
        ASSERT_NE(bruna, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->setCardAttrHelper(ges, players[0]->getPlayerId(), ZoneNames::TABLE, gisela->getId(),
                                                AttrTapped, QStringLiteral("1")),
                  Response::RespOk);
        game->setActivePhase(kEndStep);
        Server_Card *offer = offerOn(players[0]);
        ASSERT_NE(offer, nullptr);
        ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    }

    /// Moves @p card from players[0]'s battlefield to @p zone, as a client would.
    void moveFromTable(Server_Card *card, const char *zone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(zone);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// Undoes the last resolve as a client would, so the statics and state-based checks run after it.
    void undoCommand()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    }

    Server_Card *gisela = nullptr;
    Server_Card *bruna = nullptr;
};

TEST_F(MeldPairTest, GiselaAndBrunaMeldIntoBriselaAsANewObject)
{
    meld();
    // CR 701.37a / 712.4: both were exiled and Gisela's card came back as Brisela, a new object (untapped).
    EXPECT_EQ(gisela->getZone()->getName(), ZoneNames::TABLE);
    EXPECT_EQ(gisela->getActiveFace(), "Test Creature Bravo");
    EXPECT_FALSE(gisela->getTapped());
    EXPECT_GT(gisela->getZoneChanges(), 1);
    EXPECT_EQ(bruna->getZone()->getName(), ZoneNames::EXILE);
    int power = 0;
    int toughness = 0;
    ASSERT_TRUE(serverrules::basePtOf(server.library, gisela, power, toughness));
    EXPECT_EQ(power, 9);
    EXPECT_EQ(toughness, 10);
    int links = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        links += entry.melded && entry.exiledWith && entry.sourceCard == gisela && entry.remembered.size() == 1 &&
                 entry.remembered.first().card == bruna;
    }
    EXPECT_EQ(links, 1);
    // One undo unit: both halves come back as they were, Gisela tapped again.
    undoCommand();
    EXPECT_EQ(gisela->getZone()->getName(), ZoneNames::TABLE);
    EXPECT_EQ(bruna->getZone()->getName(), ZoneNames::TABLE);
    EXPECT_EQ(gisela->getActiveFace(), QString());
    EXPECT_TRUE(gisela->getTapped());
    for (const EffectStatic &entry : game->getEffectStatics()) {
        EXPECT_FALSE(entry.melded);
    }
}

TEST_F(MeldPairTest, BothCardsGoWhereBriselaGoes)
{
    meld();
    ASSERT_EQ(gisela->getActiveFace(), "Test Creature Bravo");
    moveFromTable(gisela, ZoneNames::GRAVE);
    // CR 712.4c: the melded permanent's two cards go to the graveyard together.
    EXPECT_EQ(gisela->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(bruna->getZone()->getName(), ZoneNames::GRAVE);
    for (const EffectStatic &entry : game->getEffectStatics()) {
        EXPECT_FALSE(entry.melded);
    }
    // Undoing the follow puts Bruna back in exile; it is not moved again while Brisela's card is in the graveyard.
    undoCommand();
    EXPECT_EQ(bruna->getZone()->getName(), ZoneNames::EXILE);
    EXPECT_EQ(gisela->getZone()->getName(), ZoneNames::GRAVE);
    // A second follow-up check changes nothing: the link ended with the follow.
    GameEventStorage ges;
    exilelinks::followMelded(game, ges);
    EXPECT_EQ(bruna->getZone()->getName(), ZoneNames::EXILE);
}

// #4660: the melded permanent is followed by serial. Its record's address hint is stale (another permanent sits there),
// yet when the melded card goes the other half still follows it.
TEST_F(MeldPairTest, TheOtherHalfFollowsAMeldedPermanentWhoseAddressHintIsStale)
{
    meld();
    Server_Card *bystander = enter(players[0], "Test Bear");
    ASSERT_NE(bystander, nullptr);
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.melded) {
            auto &mutableEntry = const_cast<EffectStatic &>(entry);
            mutableEntry.sourceCard = bystander;
            mutableEntry.remembered.first().card = bystander; // the other half's record: stale too
        }
    }
    moveFromTable(gisela, ZoneNames::GRAVE);
    EXPECT_EQ(bruna->getZone()->getName(), ZoneNames::GRAVE);
}

TEST_F(MeldPairTest, ACardLeftInExileWhenBriselaIsExiled)
{
    meld();
    moveFromTable(gisela, ZoneNames::EXILE);
    EXPECT_EQ(gisela->getZone()->getName(), ZoneNames::EXILE);
    EXPECT_EQ(bruna->getZone()->getName(), ZoneNames::EXILE);
}

TEST_F(MeldPairTest, AMeldWithoutBrunaIsRefused)
{
    startGame();
    gisela = enter(players[0], "Test Creature Alpha");
    ASSERT_NE(gisela, nullptr);
    game->setActivePhase(kEndStep);
    // The intervening if (IsPresent2$) keeps the trigger off the stack; if it were offered, the resolve refuses.
    if (Server_Card *offer = offerOn(players[0])) {
        EXPECT_EQ(resolve(players[0], offer), Response::RespContextError);
    }
    EXPECT_EQ(gisela->getActiveFace(), QString());
    EXPECT_EQ(gisela->getZone()->getName(), ZoneNames::TABLE);
}

} // namespace
