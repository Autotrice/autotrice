/** @file play_exile_test.cpp
 *  @brief PLAY-EXILE: ChooseCard from exile followed by Play Defined$ ChosenCard, a Play pool in the caster's own
 *         exile, Play Defined$ Imprinted / ExiledWith and ForgetOtherRemembered$, with undo. Made-up scripts only.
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
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng = nullptr; is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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

const char *const kScripts[][2] = {
    {"exile_choose",
     "Name:Test Exile Choose\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | ChangeType$ Sorcery.YouOwn | "
     "ChangeNum$ 2 | Mandatory$ True | RememberChanged$ True | SubAbility$ DBChoose\n"
     "SVar:DBChoose:DB$ ChooseCard | Choices$ Card.IsRemembered+nonLand | ChoiceZone$ Exile | Mandatory$ True | "
     "SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Defined$ ChosenCard | ValidSA$ Spell | WithoutManaCost$ True\n"},
    {"exile_pool", "Name:Test Exile Pool\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Exile | ValidSA$ Spell | WithoutManaCost$ True\n"},
    {"forget_others",
     "Name:Test Forget Others\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | ChangeType$ Sorcery.YouOwn | "
     "ChangeNum$ 2 | Mandatory$ True | RememberChanged$ True | SubAbility$ DBChoose\n"
     "SVar:DBChoose:DB$ ChooseCard | Choices$ Card.IsRemembered | ChoiceZone$ Exile | Mandatory$ True | "
     "ForgetOtherRemembered$ True | SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell | WithoutManaCost$ True\n"},
    {"vessel",
     "Name:Test Vessel\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigPlay\n"
     "SVar:TrigPlay:DB$ Play | Defined$ Imprinted | ValidSA$ Spell | WithoutManaCost$ True\n"},
    {"pooler",
     "Name:Test Pooler\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigPlay\n"
     "SVar:TrigPlay:DB$ Play | Valid$ Card.IsImprinted+YouOwn | ValidZone$ Exile | ValidSA$ Spell | "
     "WithoutManaCost$ True\n"},
    {"pooler_record",
     "Name:Test Pooler Record\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigPlay\n"
     "SVar:TrigPlay:DB$ Play | Valid$ Card.IsImprinted+ExiledWithSource | ValidZone$ Exile | ValidSA$ Spell | "
     "WithoutManaCost$ True\n"},
    {"pool_other",
     "Name:Test Pool Other\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChoose\n"
     "SVar:TrigChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Valid$ Card.IsImprinted+nonLand | ValidZone$ Exile | Controller$ ChosenPlayer | "
     "WithoutManaCost$ True\n"},
    {"copy_other",
     "Name:Test Copy Other\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChoose\n"
     "SVar:TrigChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Valid$ Card.IsImprinted | ValidZone$ Exile | Controller$ ChosenPlayer | CopyCard$ True | "
     "WithoutManaCost$ True\n"},
    {"hand_pool_other",
     "Name:Test Hand Pool Other\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChoose\n"
     "SVar:TrigChoose:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Valid$ Card.ControlledBy ChosenPlayer | ValidZone$ Hand | ValidSA$ Spell | "
     "Controller$ ChosenPlayer | WithoutManaCost$ True | Amount$ All\n"},
    {"cast_target_hand",
     "Name:Test Cast Target Hand\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ Play | ValidTgts$ Player.Opponent | Valid$ Card.ControlledBy Targeted | ValidZone$ Hand | "
     "ValidSA$ Spell | Controller$ Targeted | WithoutManaCost$ True | Amount$ All\n"},
    {"cast_their_hand", "Name:Test Cast Their Hand\nManaCost:2 U\nTypes:Sorcery\n"
                        "A:SP$ Play | ValidTgts$ Player.Opponent | Valid$ Card.TargetedPlayerCtrl | ValidZone$ Hand | "
                        "ValidSA$ Spell | WithoutManaCost$ True | Amount$ All\n"},
    {"keeper",
     "Name:Test Keeper\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | Hidden$ True | "
     "ChangeType$ Sorcery.YouOwn | ChangeNum$ 2 | Mandatory$ True\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigPlay\n"
     "SVar:TrigPlay:DB$ Play | Defined$ ExiledWith | ValidSA$ Spell | WithoutManaCost$ True\n"},
    {"digger",
     "Name:Test Digger\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDig\n"
     "SVar:TrigDig:DB$ Dig | Defined$ You | DigNum$ 2 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True\n"},
    {"digger_zero",
     "Name:Test Digger Zero\nManaCost:2\nTypes:Creature Golem\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDig\n"
     "SVar:TrigDig:DB$ Dig | Defined$ You | DigNum$ 2 | ChangeNum$ 0 | DestinationZone$ Exile | Imprint$ True\n"},
    {"two_drop", "Name:Test Two Drop\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"three_drop", "Name:Test Three Drop\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"five_drop", "Name:Test Five Drop\nManaCost:4 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Exile Choose", "Test Exile Pool", "Test Three Drop", "Test Five Drop", "Test Forget Others",
          "Test Vessel", "Test Keeper", "Test Two Drop", "Test Digger", "Test Digger Zero", "Test Pooler",
          "Test Pooler Record", "Test Pool Other", "Test Copy Other", "Test Hand Pool Other", "Test Cast Target Hand",
          "Test Cast Their Hand"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest promptRequestOf(const GameEventStorage &ges)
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

class PlayExileTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame(bool automate)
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

    static void emptyHand(Server_Player *player)
    {
        Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, hand, {&move}, player->getZones().value(ZoneNames::DECK), 0, 0),
                      Response::RespOk);
        }
    }

    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        for (const char *fromName : {ZoneNames::DECK, ZoneNames::HAND}) {
            Server_CardZone *from = player->getZones().value(fromName);
            Server_CardZone *dest = player->getZones().value(destZoneName);
            if (from == dest) {
                continue;
            }
            const QList<Server_Card *> cards = from->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, from, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                    return dest->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return caster->cmdResolveCard(cmd, rc, ges);
    }

    /// A spell on @p caster's stack aimed at @p target player, as a client draws it.
    static Response::ResponseCode aimAtPlayer(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode
    answerPrompt(Server_Player *responder, int promptId, unsigned optionIndex, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(optionIndex);
        ResponseContainer rc(0);
        return responder->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *caster)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdUndoResolve(cmd, rc, ges);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (const Server_Card *c : player->getZones().value(zoneName)->getCards()) {
            if (c->getName() == name) {
                return true;
            }
        }
        return false;
    }

    /// Moves a card from hand onto the battlefield as a client would, so its enter trigger is offered.
    Server_Card *enter(const QString &name)
    {
        Server_Player *me = players[0];
        Server_Card *card = moveFromDeck(me, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(me->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(me->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(me->processGameCommand(command, rc, ges), Response::RespOk);
        return me->getZones().value(ZoneNames::TABLE)->getCards().last();
    }

    Server_Card *offeredTrigger() const
    {
        for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Empties the hand, then puts @p spell on the stack and both test sorceries in @p zone.
    Server_Card *setUp(const char *spell, const char *zone)
    {
        Server_Player *me = players[0];
        Server_CardZone *hand = me->getZones().value(ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            EXPECT_EQ(me->moveCard(ges, hand, {&move}, me->getZones().value(ZoneNames::DECK), 0, 0), Response::RespOk);
        }
        moveFromDeck(me, "Test Three Drop", zone);
        moveFromDeck(me, "Test Five Drop", zone);
        return moveFromDeck(me, spell, ZoneNames::STACK);
    }

    /// Resolves @p spell, picks the first option of the card prompt, and checks that one sorcery was cast.
    void resolveAndPick(Server_Card *spell)
    {
        Server_Player *me = players[0];
        GameEventStorage ges;
        ASSERT_EQ(resolveCard(me, spell, ges), Response::RespOk);
        const Event_PromptRequest req = promptRequestOf(ges);
        ASSERT_TRUE(req.has_prompt());
        EXPECT_EQ(req.prompt().options_size(), 2);
        GameEventStorage answerGes;
        ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);
        EXPECT_NE(inZone(me, ZoneNames::STACK, "Test Three Drop"), inZone(me, ZoneNames::STACK, "Test Five Drop"));
        EXPECT_NE(inZone(me, ZoneNames::EXILE, "Test Three Drop"), inZone(me, ZoneNames::EXILE, "Test Five Drop"));
    }
};

TEST(PlayExileSupport, ExileChoiceAndExilePool)
{
    for (int i : {0, 1, 2, 3, 4}) {
        const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kScripts[i][1]));
        for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
            EXPECT_TRUE(a.supported) << a.reasons.join(QLatin1Char(',')).toStdString();
        }
    }
    // A card chosen by an earlier resolve needs no remembering in this chain.
    const rules::CardScript kept = rules::CardScript::parse(
        "Name:Test Kept\nManaCost:U\nTypes:Sorcery\nA:SP$ Play | Defined$ ChosenCard | WithoutManaCost$ True\n");
    EXPECT_TRUE(rules::checkSupport(kept.faces.first()).abilities.first().supported);
    // A choice mixing remembered and other exiled cards would need two pools.
    const rules::CardScript mixed =
        rules::CardScript::parse("Name:Test Mixed\nManaCost:U\nTypes:Sorcery\n"
                                 "A:SP$ ChooseCard | Choices$ Card.IsRemembered,Card.YouOwn | ChoiceZone$ Exile\n");
    EXPECT_FALSE(rules::checkSupport(mixed.faces.first()).abilities.first().supported);
}

TEST_F(PlayExileTest, ChoosesAmongTheCardsJustExiledCastsItAndUndoes)
{
    startGame(true);
    Server_Card *spell = setUp("Test Exile Choose", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    resolveAndPick(spell);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Three Drop"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Five Drop"));
}

TEST_F(PlayExileTest, CastsFromTheCastersOwnExile)
{
    startGame(true);
    Server_Card *spell = setUp("Test Exile Pool", ZoneNames::EXILE);
    ASSERT_NE(spell, nullptr);
    resolveAndPick(spell);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Five Drop"));
}

TEST_F(PlayExileTest, CastsAnImprintedCardOnlyWhileItIsExiled)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *three = moveFromDeck(me, "Test Three Drop", ZoneNames::EXILE);
    Server_Card *five = moveFromDeck(me, "Test Five Drop", ZoneNames::EXILE);
    Server_Card *two = moveFromDeck(me, "Test Two Drop", ZoneNames::GRAVE);
    Server_Card *vessel = enter("Test Vessel");
    // Kept by an earlier resolve; the one in the graveyard is no longer a candidate.
    vessel->setImprintedCards({three, five, two});
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    resolveAndPick(offer);
    EXPECT_TRUE(inZone(me, ZoneNames::GRAVE, "Test Two Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
}

TEST_F(PlayExileTest, ImprintedValidPoolCastsOnlyImprintedCardsStillInExile)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *three = moveFromDeck(me, "Test Three Drop", ZoneNames::EXILE);
    Server_Card *five = moveFromDeck(me, "Test Five Drop", ZoneNames::EXILE);
    moveFromDeck(me, "Test Two Drop", ZoneNames::EXILE); // exiled but never imprinted
    Server_Card *pooler = enter("Test Pooler");
    pooler->setImprintedCards({three, five});
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    resolveAndPick(offer);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Two Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
}

TEST_F(PlayExileTest, ImprintedExiledWithSourcePoolCastsTheImprintedCardsAndUndoes)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *three = moveFromDeck(me, "Test Three Drop", ZoneNames::EXILE);
    Server_Card *five = moveFromDeck(me, "Test Five Drop", ZoneNames::EXILE);
    moveFromDeck(me, "Test Two Drop", ZoneNames::EXILE); // exiled but never imprinted
    Server_Card *pooler = enter("Test Pooler Record");
    pooler->setImprintedCards({three, five});
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    resolveAndPick(offer);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Two Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
}

TEST_F(PlayExileTest, DigImprintsTheExiledCardsOnTheSourceAndUndoes)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *digger = enter("Test Digger");
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    const int exileBefore = me->getZones().value(ZoneNames::EXILE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, offer, ges), Response::RespOk);
    Server_CardZone *exile = me->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), exileBefore + 2);
    const QList<Server_Card *> imprinted = digger->getImprintedCards();
    ASSERT_EQ(imprinted.size(), 2);
    for (Server_Card *card : imprinted) {
        EXPECT_EQ(card->getZone(), exile);
    }
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(digger->getImprintedCards().isEmpty());
}

TEST_F(PlayExileTest, DigImprintingNothingLeavesTheSourceUntouched)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *digger = enter("Test Digger Zero");
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, offer, ges), Response::RespOk);
    EXPECT_TRUE(digger->getImprintedCards().isEmpty());
}

TEST_F(PlayExileTest, DigDoesNotImprintOntoASourceThatLeftTheBattlefield)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *digger = enter("Test Digger");
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    Server_CardZone *table = me->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = me->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(digger->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(me->moveCard(moveGes, table, {&move}, grave, 0, 0), Response::RespOk);
    const int exileBefore = me->getZones().value(ZoneNames::EXILE)->getCards().size();
    offer = offeredTrigger();
    if (offer) {
        GameEventStorage ges;
        resolveCard(me, offer, ges);
    }
    // The trigger still does what it can (CR 608.2): the two cards are exiled. The Digger in the graveyard is a new
    // object (CR 400.7), so nothing is imprinted onto it; since #1953 the resolve keeps those cards in its own memory.
    ASSERT_NE(offer, nullptr);
    EXPECT_EQ(me->getZones().value(ZoneNames::EXILE)->getCards().size(), exileBefore + 2);
    EXPECT_TRUE(digger->getImprintedCards().isEmpty());
}

TEST_F(PlayExileTest, WithNothingImprintedPlayDoesNothing)
{
    startGame(true);
    moveFromDeck(players[0], "Test Three Drop", ZoneNames::EXILE);
    enter("Test Vessel");
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(players[0], offer, ges), Response::RespOk);
    EXPECT_FALSE(promptRequestOf(ges).has_prompt());
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Three Drop"));
}

TEST_F(PlayExileTest, CastsACardExiledWithTheSourceAndNoOther)
{
    startGame(true);
    Server_Player *me = players[0];
    moveFromDeck(me, "Test Three Drop", ZoneNames::GRAVE);
    moveFromDeck(me, "Test Five Drop", ZoneNames::GRAVE);
    // Already in exile, so not exiled with the Keeper.
    moveFromDeck(me, "Test Two Drop", ZoneNames::EXILE);
    Server_Card *keeper = enter("Test Keeper");
    Server_Card *exileOffer = offeredTrigger();
    ASSERT_NE(exileOffer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, exileOffer, ges), Response::RespOk);
    ASSERT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    ASSERT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));

    GameCommand command;
    auto *die = command.MutableExtension(Command_MoveCard::ext);
    die->set_start_player_id(me->getPlayerId());
    die->set_start_zone(ZoneNames::TABLE);
    die->mutable_cards_to_move()->add_card()->set_card_id(keeper->getId());
    die->set_target_player_id(me->getPlayerId());
    die->set_target_zone(ZoneNames::GRAVE);
    die->set_x(0);
    die->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage dieGes;
    ASSERT_EQ(me->processGameCommand(command, rc, dieGes), Response::RespOk);

    Server_Card *playOffer = offeredTrigger();
    ASSERT_NE(playOffer, nullptr);
    resolveAndPick(playOffer);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Two Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
}

TEST_F(PlayExileTest, ForgetOtherRememberedLeavesOnlyTheChosenCardToPlay)
{
    startGame(true);
    Server_Card *spell = setUp("Test Forget Others", ZoneNames::GRAVE);
    ASSERT_NE(spell, nullptr);
    // One pick casts it: had both stayed remembered, Play would ask which one before casting.
    resolveAndPick(spell);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Three Drop"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Five Drop"));
}

TEST_F(PlayExileTest, AutomationOffCastsNothing)
{
    startGame(false);
    Server_Card *spell = setUp("Test Exile Pool", ZoneNames::EXILE);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolveCard(players[0], spell, ges);
    EXPECT_FALSE(promptRequestOf(ges).has_prompt());
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Three Drop"));
}

TEST_F(PlayExileTest, ChosenPlayerCastsFromAnImprintedPoolAndUndoes)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *three = moveFromDeck(me, "Test Three Drop", ZoneNames::EXILE);
    Server_Card *five = moveFromDeck(me, "Test Five Drop", ZoneNames::EXILE);
    Server_Card *pooler = enter("Test Pool Other");
    pooler->setImprintedCards({three, five});
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, offer, ges), Response::RespOk);
    // ChoosePlayer: the opponent cast it.
    Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage chooseGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, chooseGes), Response::RespOk);
    // The chosen player picks which imprinted card to cast.
    req = promptRequestOf(chooseGes);
    ASSERT_TRUE(req.has_prompt());
    EXPECT_EQ(req.prompt().responder_player_id(), players[1]->getPlayerId());
    EXPECT_EQ(req.prompt().options_size(), 2);
    GameEventStorage castGes;
    ASSERT_EQ(answerPrompt(players[1], req.prompt().prompt_id(), 0, castGes), Response::RespOk);
    const bool threeCast = inZone(players[1], ZoneNames::STACK, "Test Three Drop");
    const bool fiveCast = inZone(players[1], ZoneNames::STACK, "Test Five Drop");
    EXPECT_NE(threeCast, fiveCast) << "exactly one card is cast, by the chosen player";
    EXPECT_FALSE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
}

TEST_F(PlayExileTest, ChosenPlayerCopiesFromAnImprintedPoolAndUndoRemovesTheCopy)
{
    startGame(true);
    Server_Player *me = players[0];
    Server_Card *three = moveFromDeck(me, "Test Three Drop", ZoneNames::EXILE);
    Server_Card *five = moveFromDeck(me, "Test Five Drop", ZoneNames::EXILE);
    Server_Card *pooler = enter("Test Copy Other");
    pooler->setImprintedCards({three, five});
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, offer, ges), Response::RespOk);
    Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage chooseGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, chooseGes), Response::RespOk);
    req = promptRequestOf(chooseGes);
    ASSERT_TRUE(req.has_prompt());
    EXPECT_EQ(req.prompt().responder_player_id(), players[1]->getPlayerId());
    GameEventStorage castGes;
    ASSERT_EQ(answerPrompt(players[1], req.prompt().prompt_id(), 0, castGes), Response::RespOk);
    // A token copy is on the chosen player's stack; the imprinted cards stay in exile.
    Server_CardZone *theirStack = players[1]->getZones().value(ZoneNames::STACK);
    ASSERT_EQ(theirStack->getCards().size(), 1);
    EXPECT_FALSE(theirStack->getCards().first()->getCopyOf().isEmpty());
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::EXILE, "Test Five Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(players[1]->getZones().value(ZoneNames::STACK)->getCards().isEmpty());
}

TEST_F(PlayExileTest, PoolSearchesEveryPlayersZonesAndTheChosenPlayerCastsTheirOwnCard)
{
    startGame(true);
    Server_Player *me = players[0];
    emptyHand(players[1]);
    moveFromDeck(players[1], "Test Three Drop", ZoneNames::HAND);
    moveFromDeck(players[1], "Test Five Drop", ZoneNames::HAND);
    enter("Test Hand Pool Other");
    Server_Card *offer = offeredTrigger();
    ASSERT_NE(offer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, offer, ges), Response::RespOk);
    Event_PromptRequest req = promptRequestOf(ges);
    ASSERT_TRUE(req.has_prompt());
    GameEventStorage chooseGes;
    ASSERT_EQ(answerPrompt(me, req.prompt().prompt_id(), 0, chooseGes), Response::RespOk);
    // Both of the chosen player's spells are cast, from their own hand.
    EXPECT_TRUE(inZone(players[1], ZoneNames::STACK, "Test Three Drop"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::STACK, "Test Five Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Three Drop"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Five Drop"));
}

TEST_F(PlayExileTest, TargetedPlayerCastsFromTheirOwnHandAndUndoes)
{
    startGame(true);
    Server_Player *me = players[0];
    emptyHand(players[1]);
    moveFromDeck(players[1], "Test Three Drop", ZoneNames::HAND);
    moveFromDeck(players[1], "Test Five Drop", ZoneNames::HAND);
    Server_Card *spell = moveFromDeck(me, "Test Cast Target Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aimAtPlayer(me, spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, spell, ges), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::STACK, "Test Three Drop"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::STACK, "Test Five Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Three Drop"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Five Drop"));
}

TEST_F(PlayExileTest, CasterCastsFromTheTargetedPlayersHandAndUndoes)
{
    startGame(true);
    Server_Player *me = players[0];
    emptyHand(players[1]);
    moveFromDeck(players[1], "Test Three Drop", ZoneNames::HAND);
    moveFromDeck(players[1], "Test Five Drop", ZoneNames::HAND);
    Server_Card *spell = moveFromDeck(me, "Test Cast Their Hand", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(aimAtPlayer(me, spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(me, spell, ges), Response::RespOk);
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Three Drop"));
    EXPECT_TRUE(inZone(me, ZoneNames::STACK, "Test Five Drop"));
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Three Drop"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Five Drop"));
}

} // namespace
