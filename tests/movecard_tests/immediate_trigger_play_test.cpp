/** @file immediate_trigger_play_test.cpp
 *  @brief Tests for ImmediateTrigger (reflexive triggers), Play (WithoutManaCost$, CopyCard$ True|False), and
 *         dynamic cmcLEX / TriggerRemembered$CardManaCost target validation, including undo.
 *         Scripts are made-up cards in Forge syntax.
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
    {"mill_sage",
     "Name:Test Mill Sage\n"
     "ManaCost:2 W U B\n"
     "Types:Creature Wizard\n"
     "PT:4/5\n"
     "T:Mode$ SpellCast | ValidCard$ Card.YouCtrl | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ "
     "TrigMill\n"
     "SVar:TrigMill:DB$ Mill | Defined$ Opponent | NumCards$ 2 | RememberMilled$ True | SubAbility$ DBImm\n"
     "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
     "RememberObjects$ TriggeredCardLKICopy | Execute$ TrigExile | SubAbility$ DBCleanup\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
     "ValidTgts$ Enchantment.OppOwn+cmcLEX,Instant.OppOwn+cmcLEX,Sorcery.OppOwn+cmcLEX | RememberChanged$ True | "
     "SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Valid$ Card.IsRemembered | ValidZone$ Exile | Controller$ You | CopyCard$ True | "
     "WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | Amount$ All | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:TriggerRemembered$CardManaCost\n"},
    {"grave_counter", "Name:Test Grave Counter\n"
                      "Types:Enchantment\n"
                      "T:Mode$ DamageDone | ValidTarget$ Player | TriggerZones$ Battlefield | Execute$ TrigImm\n"
                      "SVar:TrigImm:DB$ ImmediateTrigger | Execute$ TrigGain\n"
                      "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ Y\n"
                      "SVar:Y:Count$ValidGraveyard Creature.OwnedBy Spawner>TriggeredTarget\n"},
    {"ping", "Name:Test Ping\n"
             "ManaCost:R\n"
             "Types:Instant\n"
             "A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1\n"},
    {"three_drop", "Name:Test Three Drop\n"
                   "ManaCost:2 U\n"
                   "Types:Sorcery\n"
                   "A:SP$ Draw | NumCards$ 1\n"},
    {"cheap_bolt", "Name:Test Cheap Bolt\n"
                   "ManaCost:1 R\n"
                   "Types:Instant\n"
                   "A:SP$ GainLife | LifeAmount$ 3\n"},
    {"big_blast", "Name:Test Big Blast\n"
                  "ManaCost:3 R\n"
                  "Types:Instant\n"
                  "A:SP$ GainLife | LifeAmount$ 5\n"},
    {"bear", "Name:Test Bear\n"
             "ManaCost:1 G\n"
             "Types:Creature Bear\n"
             "PT:2/2\n"},
    {"own_free_cast",
     "Name:Test Own Free Cast\n"
     "ManaCost:U\n"
     "Types:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.YouOwn,Sorcery.YouOwn | "
     "RememberChanged$ True | SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidZone$ Exile | Controller$ You | CopyCard$ False | "
     "WithoutManaCost$ True | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"enemy_free_cast",
     "Name:Test Enemy Free Cast\n"
     "ManaCost:U\n"
     "Types:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Instant.OppOwn,Sorcery.OppOwn | "
     "RememberChanged$ True | SubAbility$ DBPlay\n"
     "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidZone$ Exile | Controller$ You | CopyCard$ False | "
     "WithoutManaCost$ True | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mill Sage", "Test Grave Counter", "Test Ping", "Test Three Drop", "Test Cheap Bolt",
                             "Test Big Blast", "Test Own Free Cast", "Test Enemy Free Cast"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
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

class ImmediateTriggerPlayTest : public ::testing::Test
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
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
    }

    static Server_Card *moveFromDeck(Server_Player *player, const QString &name, const QString &destZoneName)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(destZoneName);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, dest->getCards().size(), 0), Response::RespOk);
                return dest->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Server_Card *castFromHand(Server_Player *player, Server_Card *card)
    {
        const QString name = card->getName();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        for (Server_Card *c : stack->getCards()) {
            if (c->getName() == name && !c->isOfferedTrigger()) {
                return c;
            }
        }
        return nullptr;
    }

    static int drawArrow(Server_Player *caster,
                         const Server_Card *from,
                         Server_Player *targetPlayer,
                         const QString &targetZone,
                         const Server_Card *targetCard)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(targetPlayer->getPlayerId());
        cmd.set_target_zone(targetZone.toStdString());
        cmd.set_target_card_id(targetCard->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return caster->getArrows().last()->getId();
    }

    static void clearArrows(Server_Player *caster)
    {
        QList<int> ids;
        for (Server_Arrow *a : caster->getArrows()) {
            ids.append(a->getId());
        }
        for (int id : ids) {
            Command_DeleteArrow cmd;
            cmd.set_arrow_id(id);
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(caster->cmdDeleteArrow(cmd, rc, ges), Response::RespOk);
        }
    }

    static Response::ResponseCode resolveCard(Server_Player *caster, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return caster->cmdResolveCard(cmd, rc, ges);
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

    static int lifeOf(const Server_Player *p)
    {
        return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

TEST_F(ImmediateTriggerPlayTest, ReflexiveTriggerFullChainAndUndo)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Player *p2 = players[2];

    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Mill Sage"), ZoneNames::TABLE), nullptr);
    Server_Card *threeDropInHand = moveFromDeck(p0, QStringLiteral("Test Three Drop"), ZoneNames::HAND);
    ASSERT_NE(threeDropInHand, nullptr);

    Server_Card *cheapBolt = moveFromDeck(p1, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    Server_Card *bigBlast = moveFromDeck(p1, QStringLiteral("Test Big Blast"), ZoneNames::GRAVE);
    Server_Card *bear = moveFromDeck(p1, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(cheapBolt, nullptr);
    ASSERT_NE(bigBlast, nullptr);
    ASSERT_NE(bear, nullptr);

    const int p1DeckBefore = p1->getZones().value(ZoneNames::DECK)->getCards().size();
    const int p2DeckBefore = p2->getZones().value(ZoneNames::DECK)->getCards().size();

    // Casting a 3-CMC spell triggers Test Mill Sage and stamps offeredEventCmc == 3 on the trigger offer.
    ASSERT_NE(castFromHand(p0, threeDropInHand), nullptr);
    Server_CardZone *p0Stack = p0->getZones().value(ZoneNames::STACK);
    Server_Card *mainOffer = nullptr;
    for (Server_Card *c : p0Stack->getCards()) {
        if (c->isOfferedTrigger() && c->getName() == QLatin1String("Test Mill Sage")) {
            mainOffer = c;
        }
    }
    ASSERT_NE(mainOffer, nullptr);
    EXPECT_EQ(mainOffer->getOfferedEventCmc(), 3);

    // Resolving the main trigger mills both opponents for 2 and offers the reflexive trigger token carrying CMC 3.
    GameEventStorage resolveMainGes;
    ASSERT_EQ(resolveCard(p0, mainOffer, resolveMainGes), Response::RespOk);
    EXPECT_EQ(p1->getZones().value(ZoneNames::DECK)->getCards().size(), p1DeckBefore - 2);
    EXPECT_EQ(p2->getZones().value(ZoneNames::DECK)->getCards().size(), p2DeckBefore - 2);

    Server_Card *reflexOffer = nullptr;
    for (Server_Card *c : p0Stack->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflexOffer = c;
        }
    }
    ASSERT_NE(reflexOffer, nullptr);
    EXPECT_EQ(reflexOffer->getOfferedTriggerSvar(), QLatin1String("TrigExile"));
    EXPECT_EQ(reflexOffer->getOfferedEventCmc(), 3);

    // Undo of the main trigger right after resolving withdraws the reflexive trigger and returns milled cards.
    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(p1->getZones().value(ZoneNames::DECK)->getCards().size(), p1DeckBefore);
    EXPECT_EQ(p2->getZones().value(ZoneNames::DECK)->getCards().size(), p2DeckBefore);
    mainOffer = nullptr;
    for (Server_Card *c : p0Stack->getCards()) {
        EXPECT_NE(c->getOfferedTrigger(), rules::kImmediateTriggerOffer);
        if (c->isOfferedTrigger() && c->getName() == QLatin1String("Test Mill Sage")) {
            mainOffer = c;
        }
    }
    ASSERT_NE(mainOffer, nullptr);
    EXPECT_EQ(mainOffer->getOfferedEventCmc(), 3);

    // Re-resolve the restored main trigger -> reflexive trigger offered again carrying CMC 3.
    GameEventStorage resolveMainAgainGes;
    ASSERT_EQ(resolveCard(p0, mainOffer, resolveMainAgainGes), Response::RespOk);
    reflexOffer = nullptr;
    for (Server_Card *c : p0Stack->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflexOffer = c;
        }
    }
    ASSERT_NE(reflexOffer, nullptr);
    EXPECT_EQ(reflexOffer->getOfferedTriggerSvar(), QLatin1String("TrigExile"));
    EXPECT_EQ(reflexOffer->getOfferedEventCmc(), 3);

    // QueryValidTargets on the reflexive trigger lists only the <= 3 CMC opponent instant (not CMC 4 or creature).
    Command_QueryValidTargets vtCmd;
    vtCmd.set_zone(ZoneNames::STACK);
    vtCmd.set_card_id(reflexOffer->getId());
    ResponseContainer vtRc(0);
    GameEventStorage vtGes;
    ASSERT_EQ(p0->cmdQueryValidTargets(vtCmd, vtRc, vtGes), Response::RespOk);
    ASSERT_NE(vtRc.getResponseExtension(), nullptr);
    const auto *vtResp = dynamic_cast<const Response_ValidTargets *>(vtRc.getResponseExtension());
    ASSERT_NE(vtResp, nullptr);
    EXPECT_EQ(vtResp->status(), Response_ValidTargets::OK);
    bool cheapLegal = false;
    bool bigLegal = false;
    bool bearLegal = false;
    for (const auto &ref : vtResp->legal_cards()) {
        if (ref.player_id() == p1->getPlayerId() && ref.card_id() == cheapBolt->getId()) {
            cheapLegal = true;
        }
        if (ref.player_id() == p1->getPlayerId() && ref.card_id() == bigBlast->getId()) {
            bigLegal = true;
        }
        if (ref.player_id() == p1->getPlayerId() && ref.card_id() == bear->getId()) {
            bearLegal = true;
        }
    }
    EXPECT_TRUE(cheapLegal);
    EXPECT_FALSE(bigLegal);
    EXPECT_FALSE(bearLegal);

    // Targeting the 4-CMC instant is refused after confirming Optional$ True because 4 > X (3).
    drawArrow(p0, reflexOffer, p1, ZoneNames::GRAVE, bigBlast);
    GameEventStorage badTargetGes;
    ASSERT_EQ(resolveCard(p0, reflexOffer, badTargetGes), Response::RespOk);
    const Event_PromptRequest badReq = promptRequestOf(badTargetGes);
    ASSERT_TRUE(badReq.has_prompt());
    GameEventStorage badAnswerGes;
    EXPECT_NE(answerPrompt(p0, badReq.prompt().prompt_id(), 0, badAnswerGes), Response::RespOk);
    EXPECT_TRUE(p1->getZones().value(ZoneNames::EXILE)->getCards().isEmpty());
    clearArrows(p0);

    // Targeting the 2-CMC instant prompts for Optional$ True; answering "yes" exiles it and puts a copy on P0's stack.
    drawArrow(p0, reflexOffer, p1, ZoneNames::GRAVE, cheapBolt);
    GameEventStorage promptGes;
    ASSERT_EQ(resolveCard(p0, reflexOffer, promptGes), Response::RespOk);
    const Event_PromptRequest req = promptRequestOf(promptGes);
    ASSERT_TRUE(req.has_prompt());
    EXPECT_EQ(req.prompt().kind(), ServerInfo_Prompt::CONFIRM);

    GameEventStorage answerGes;
    ASSERT_EQ(answerPrompt(p0, req.prompt().prompt_id(), 0, answerGes), Response::RespOk);

    // Original card is now in P1's exile; a token copy is on P0's stack.
    Server_CardZone *p1Exile = p1->getZones().value(ZoneNames::EXILE);
    ASSERT_EQ(p1Exile->getCards().size(), 1);
    EXPECT_EQ(p1Exile->getCards().first()->getName(), QLatin1String("Test Cheap Bolt"));

    Server_Card *copySpell = nullptr;
    for (Server_Card *c : p0Stack->getCards()) {
        if (!c->isOfferedTrigger() && c->getName() == QLatin1String("Test Cheap Bolt") && c->getDestroyOnZoneChange()) {
            copySpell = c;
        }
    }
    ASSERT_NE(copySpell, nullptr);
    EXPECT_EQ(copySpell->getCopyOf(), QLatin1String("Test Cheap Bolt"));

    // Undo of the reflexive trigger destroys the token copy, returns Cheap Bolt to P1's graveyard, and restores
    // the reflexive trigger token with its offeredEventCmc == 3 intact.
    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_TRUE(p1Exile->getCards().isEmpty());
    cheapBolt = nullptr;
    for (Server_Card *c : p1->getZones().value(ZoneNames::GRAVE)->getCards()) {
        if (c->getName() == QLatin1String("Test Cheap Bolt")) {
            cheapBolt = c;
        }
    }
    ASSERT_NE(cheapBolt, nullptr);
    reflexOffer = nullptr;
    for (Server_Card *c : p0Stack->getCards()) {
        if (c->isOfferedTrigger() && c->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
            reflexOffer = c;
        }
    }
    ASSERT_NE(reflexOffer, nullptr);
    EXPECT_EQ(reflexOffer->getOfferedEventCmc(), 3);

    // Undo of the reflexive trigger restores the arrow reflexOffer -> cheapBolt (UNDO-FIDELITY).
    bool arrowRestored = false;
    for (Server_Arrow *a : p0->getArrows()) {
        if (a->getStartCard() == reflexOffer && a->getTargetItem() == cheapBolt) {
            arrowRestored = true;
        }
    }
    EXPECT_TRUE(arrowRestored);

    // Re-resolve the restored reflexive trigger -> exiles Cheap Bolt and creates the copy on P0's stack again.
    GameEventStorage promptGes2;
    ASSERT_EQ(resolveCard(p0, reflexOffer, promptGes2), Response::RespOk);
    const Event_PromptRequest req2 = promptRequestOf(promptGes2);
    ASSERT_TRUE(req2.has_prompt());
    GameEventStorage answerGes2;
    ASSERT_EQ(answerPrompt(p0, req2.prompt().prompt_id(), 0, answerGes2), Response::RespOk);
    copySpell = nullptr;
    for (Server_Card *c : p0Stack->getCards()) {
        if (!c->isOfferedTrigger() && c->getName() == QLatin1String("Test Cheap Bolt") && c->getDestroyOnZoneChange()) {
            copySpell = c;
        }
    }
    ASSERT_NE(copySpell, nullptr);

    // Resolving the copied spell gains P0 3 life and destroys the token copy.
    GameEventStorage copyResolveGes;
    ASSERT_EQ(resolveCard(p0, copySpell, copyResolveGes), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), 43);
    EXPECT_EQ(p0Stack->getCard(copySpell->getId()), nullptr);

    // Undo of the copied spell restores life to 40 and puts the token copy back on P0's stack.
    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), 40);
    bool copyRestored = false;
    for (Server_Card *c : p0Stack->getCards()) {
        if (!c->isOfferedTrigger() && c->getName() == QLatin1String("Test Cheap Bolt") && c->getDestroyOnZoneChange()) {
            copyRestored = true;
        }
    }
    EXPECT_TRUE(copyRestored);
}

TEST_F(ImmediateTriggerPlayTest, ReflexiveTriggerSkippedWhenNoCardsMilled)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Player *p2 = players[2];

    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Mill Sage"), ZoneNames::TABLE), nullptr);
    Server_Card *threeDropInHand = moveFromDeck(p0, QStringLiteral("Test Three Drop"), ZoneNames::HAND);
    ASSERT_NE(threeDropInHand, nullptr);

    // Empty both opponents' libraries so Mill remembers 0 cards.
    for (Server_Player *opp : {p1, p2}) {
        Server_CardZone *deck = opp->getZones().value(ZoneNames::DECK);
        Server_CardZone *exile = opp->getZones().value(ZoneNames::EXILE);
        while (!deck->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(0);
            GameEventStorage ges;
            ASSERT_EQ(opp->moveCard(ges, deck, {&move}, exile, 0, 0), Response::RespOk);
        }
    }

    ASSERT_NE(castFromHand(p0, threeDropInHand), nullptr);
    Server_CardZone *p0Stack = p0->getZones().value(ZoneNames::STACK);
    Server_Card *mainOffer = nullptr;
    for (Server_Card *c : p0Stack->getCards()) {
        if (c->isOfferedTrigger() && c->getName() == QLatin1String("Test Mill Sage")) {
            mainOffer = c;
        }
    }
    ASSERT_NE(mainOffer, nullptr);

    GameEventStorage resolveGes;
    ASSERT_EQ(resolveCard(p0, mainOffer, resolveGes), Response::RespOk);

    // ConditionPresent$ Card on Remembered was not met -> no reflexive trigger offered.
    for (Server_Card *c : p0Stack->getCards()) {
        EXPECT_NE(c->getOfferedTrigger(), rules::kImmediateTriggerOffer);
    }
}

TEST_F(ImmediateTriggerPlayTest, PlayCopyFalseCastsOwnCardAndUndoesAtomically)
{
    Server_Player *p0 = players[0];
    Server_Card *cheapBolt = moveFromDeck(p0, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    Server_Card *spell = moveFromDeck(p0, QStringLiteral("Test Own Free Cast"), ZoneNames::STACK);
    ASSERT_NE(cheapBolt, nullptr);
    ASSERT_NE(spell, nullptr);

    drawArrow(p0, spell, p0, ZoneNames::GRAVE, cheapBolt);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolveCard(p0, spell, resolveGes), Response::RespOk);

    // Test Cheap Bolt moved from graveyard -> exile -> P0's stack (as the actual card, not a token copy).
    Server_CardZone *p0Stack = p0->getZones().value(ZoneNames::STACK);
    ASSERT_EQ(p0Stack->getCards().size(), 1);
    Server_Card *casted = p0Stack->getCards().first();
    EXPECT_EQ(casted->getName(), QLatin1String("Test Cheap Bolt"));
    EXPECT_FALSE(casted->getDestroyOnZoneChange());
    EXPECT_TRUE(p0->getZones().value(ZoneNames::EXILE)->getCards().isEmpty());

    // Undo moves Test Cheap Bolt back from stack -> exile -> graveyard atomically.
    ASSERT_EQ(undoResolve(p0), Response::RespOk);
    ASSERT_EQ(p0Stack->getCards().size(), 1);
    EXPECT_EQ(p0Stack->getCards().first()->getName(), QLatin1String("Test Own Free Cast"));
    EXPECT_TRUE(p0->getZones().value(ZoneNames::EXILE)->getCards().isEmpty());
    bool boltBackInGrave = false;
    for (Server_Card *c : p0->getZones().value(ZoneNames::GRAVE)->getCards()) {
        if (c->getName() == QLatin1String("Test Cheap Bolt")) {
            boltBackInGrave = true;
        }
    }
    EXPECT_TRUE(boltBackInGrave);
}

TEST_F(ImmediateTriggerPlayTest, PlayCopyFalseRefusesOpponentsCard)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    Server_Card *oppBolt = moveFromDeck(p1, QStringLiteral("Test Cheap Bolt"), ZoneNames::GRAVE);
    Server_Card *spell = moveFromDeck(p0, QStringLiteral("Test Enemy Free Cast"), ZoneNames::STACK);
    ASSERT_NE(oppBolt, nullptr);
    ASSERT_NE(spell, nullptr);

    drawArrow(p0, spell, p1, ZoneNames::GRAVE, oppBolt);
    GameEventStorage resolveGes;
    EXPECT_NE(resolveCard(p0, spell, resolveGes), Response::RespOk);
    // Board unchanged: oppBolt stays in P1's graveyard, spell stays on P0's stack.
    EXPECT_EQ(p1->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(p0->getZones().value(ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(ImmediateTriggerPlayTest, SpawnerOwnedByCountsTheDamagedPlayersGraveyard)
{
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Grave Counter"), ZoneNames::TABLE), nullptr);
    ASSERT_NE(moveFromDeck(p0, QStringLiteral("Test Bear"), ZoneNames::GRAVE), nullptr);
    ASSERT_NE(moveFromDeck(p1, QStringLiteral("Test Bear"), ZoneNames::GRAVE), nullptr);
    ASSERT_NE(moveFromDeck(p1, QStringLiteral("Test Bear"), ZoneNames::GRAVE), nullptr);
    Server_Card *ping = moveFromDeck(p0, QStringLiteral("Test Ping"), ZoneNames::STACK);
    ASSERT_NE(ping, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(p0->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(ping->getId());
    arrow.set_target_player_id(p1->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(p0->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
    GameEventStorage pingGes;
    ASSERT_EQ(resolveCard(p0, ping, pingGes), Response::RespOk);

    const auto offered = [p0](bool reflexive) -> Server_Card * {
        for (Server_Card *c : p0->getZones().value(ZoneNames::STACK)->getCards()) {
            if (c->isOfferedTrigger() && (c->getOfferedTrigger() == rules::kImmediateTriggerOffer) == reflexive) {
                return c;
            }
        }
        return nullptr;
    };
    Server_Card *main = offered(false);
    ASSERT_NE(main, nullptr);
    GameEventStorage mainGes;
    ASSERT_EQ(resolveCard(p0, main, mainGes), Response::RespOk);
    Server_Card *reflex = offered(true);
    ASSERT_NE(reflex, nullptr);
    const int before = lifeOf(p0);
    GameEventStorage gainGes;
    ASSERT_EQ(resolveCard(p0, reflex, gainGes), Response::RespOk);
    EXPECT_EQ(lifeOf(p0), before + 2);
}

} // namespace
