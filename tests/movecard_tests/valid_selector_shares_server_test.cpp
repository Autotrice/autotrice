/** @file valid_selector_shares_server_test.cpp
 *  @brief W20-7 sharesNameWith / sharesCreatureTypeWith: valid:sharesNameWith, valid:doesNotShareNameWith,
 * valid:sharesCreatureTypeWith Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"bear", "Name:Test Bear\nManaCost:no cost\nTypes:Creature Bear\nPT:2/2\n"},
    {"wolf", "Name:Test Wolf\nManaCost:no cost\nTypes:Creature Wolf\nPT:2/2\n"},
    {"shifter", "Name:Test Shifter\nManaCost:no cost\nTypes:Creature Shapeshifter\nPT:2/2\nK:Changeling\n"},
    {"kindred", "Name:Test Kindred\nManaCost:1\nTypes:Kindred Sorcery Bear\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"equip",
     "Name:Test Banner\nManaCost:1\nTypes:Artifact Equipment\n"
     "S:Mode$ Continuous | Affected$ Creature.sharesCreatureTypeWith Equipped | AddPower$ 1 | AddToughness$ 1\n"},
    {"lord", "Name:Test Pack\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
             "S:Mode$ Continuous | Affected$ Creature | AddPower$ AffectedX | AddToughness$ AffectedX\n"
             "SVar:AffectedX:Count$Valid Creature.sharesCreatureTypeWith+Other\n"},
    {"market", "Name:Test Market\nManaCost:no cost\nTypes:Enchantment\n"
               "S:Mode$ CantBeCast | ValidCard$ Card.sharesNameWith NonToken\n"},
    {"charm", "Name:Test Charm\nManaCost:no cost\nTypes:Enchantment\n"},
    {"copier", "Name:Test Copier\nManaCost:1\nTypes:Creature Elf\nPT:2/2\n"
               "A:AB$ CopyPermanent | Cost$ 0 | Defined$ Targeted | NonLegendary$ True | "
               "ValidTgts$ Enchantment.YouCtrl+doesNotShareNameWith OtherYourBattlefield\n"},
    {"seeker",
     "Name:Test Seeker\nManaCost:no cost\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
     "ChangeType$ Instant.sharesNameWith YourGraveyard,Sorcery.sharesNameWith YourGraveyard | ChangeNum$ 1\n"},
    {"room1", "Name:Test Left\nManaCost:1\nTypes:Enchantment Room\nAlternateMode:Split\n\nALTERNATE\n\n"
              "Name:Test Right\nManaCost:1\nTypes:Enchantment Room\n"},
    {"room2", "Name:Test Other Left\nManaCost:1\nTypes:Enchantment Room\nAlternateMode:Split\n\nALTERNATE\n\n"
              "Name:Test Other Right\nManaCost:1\nTypes:Enchantment Room\n"},
    {"roomseeker", "Name:Test Room Seeker\nManaCost:no cost\nTypes:Sorcery\n"
                   "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
                   "ChangeType$ Room.doesNotShareNameWith Room.YouCtrl | ChangeNum$ 1\n"},
    {"peek", "Name:Test Peek\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
             "A:AB$ PeekAndReveal | Cost$ 0 | PeekAmount$ 1 | RevealValid$ Card.sharesCreatureTypeWith | "
             "RememberRevealed$ True\n"},
    {"manualref", "Name:Test Manual Ref\nManaCost:no cost\nTypes:Sorcery\n"
                  "A:SP$ DestroyAll | ValidCards$ Creature.sharesNameWith Targeted\n"},
    {"field", "Name:Test Field\nManaCost:no cost\nTypes:Land\n"},
    {"farmer", "Name:Test Farmer\nManaCost:no cost\nTypes:Sorcery\n"
               "A:SP$ DealDamage | ValidTgts$ Player.withMoreLandsThanYou | NumDmg$ 2\n"},
    {"chooser", "Name:Test Chooser\nManaCost:no cost\nTypes:Sorcery\n"
                "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent+withMoreLandsThanYou | "
                "SubAbility$ ChosenHit\n"
                "SVar:ChosenHit:DB$ DealDamage | Defined$ ChosenPlayer | NumDmg$ 1\n"},
    {"ward", "Name:Test Ward\nManaCost:no cost\nTypes:Artifact\n"
             "S:Mode$ CantPlayLand | Player$ Opponent.withMoreLandsThanYou\n"},
    {"moon", "Name:Test Moon\nManaCost:no cost\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Land | AddType$ Creature\n"},
    {"beast", "Name:Test Beast\nManaCost:no cost\nTypes:Creature Beast\nPT:4/4\n"},
    {"topple", "Name:Test Topple\nManaCost:no cost\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | ValidTgts$ Creature.greatestPower | Origin$ Battlefield | Destination$ Exile | "
               "SpellDescription$ Exile target creature with the greatest power.\n"},
    {"triumph", "Name:Test Triumph\nManaCost:no cost\nTypes:Sorcery\n"
                "A:SP$ PutCounter | ValidTgts$ Creature.greatestPowerControlledByYou | CounterType$ P1P1 | "
                "CounterNum$ 1 | SpellDescription$ Put a counter on target creature you control with the greatest "
                "power.\n"},
    {"weaktopple", "Name:Test Weak Topple\nManaCost:no cost\nTypes:Sorcery\n"
                   "A:SP$ ChangeZone | ValidTgts$ Creature.leastPower | Origin$ Battlefield | Destination$ Exile | "
                   "SpellDescription$ Exile target creature with the least power.\n"},
    {"bluebear", "Name:Test Blue Bear\nManaCost:1 U\nTypes:Creature Bear\nPT:2/2\n"},
    {"bluehunt", "Name:Test Blue Hunt\nManaCost:no cost\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | ValidTgts$ Creature.MostProminentColor blue | Origin$ Battlefield | "
                 "Destination$ Exile | SpellDescription$ Exile target creature.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Field", "main");
    }
    for (const char *name : {"Test Wolf",
                             "Test Shifter",
                             "Test Kindred",
                             "Test Kindred",
                             "Test Banner",
                             "Test Pack",
                             "Test Market",
                             "Test Market",
                             "Test Charm",
                             "Test Copier",
                             "Test Seeker",
                             "Test Left // Test Right",
                             "Test Left // Test Right",
                             "Test Other Left // Test Other Right",
                             "Test Room Seeker",
                             "Test Peek",
                             "Test Manual Ref",
                             "Test Farmer",
                             "Test Farmer",
                             "Test Chooser",
                             "Test Ward",
                             "Test Moon",
                             "Test Beast",
                             "Test Beast",
                             "Test Topple",
                             "Test Topple",
                             "Test Triumph",
                             "Test Triumph",
                             "Test Weak Topple",
                             "Test Weak Topple",
                             "Test Blue Bear",
                             "Test Blue Bear",
                             "Test Blue Hunt",
                             "Test Blue Hunt"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ValidSelectorSharesServerTest : public ::testing::Test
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
            if (qstrcmp(from, to) == 0) {
                continue;
            }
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

    static void attach(Server_Player *player, Server_Card *attachment, Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(attachment->getId());
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode castAndPay(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand phaseCmd;
        phaseCmd.MutableExtension(Command_SetActivePhase::ext)->set_phase(3);
        ResponseContainer rc(0);
        GameEventStorage phaseGes;
        EXPECT_EQ(player->processGameCommand(phaseCmd, rc, phaseGes), Response::RespOk);

        GameCommand moveCmd;
        auto *move = moveCmd.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        GameEventStorage moveGes;
        EXPECT_EQ(player->processGameCommand(moveCmd, rc, moveGes), Response::RespOk);

        Command_PayCost pay;
        pay.set_card_id(card->getId());
        return player->cmdPayCost(pay, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player,
                                           Server_Card *source,
                                           int index,
                                           GameEventStorage &ges,
                                           Server_Card *target = nullptr)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        const auto code = player->cmdActivateAbility(cmd, rc, ges);
        if (code == Response::RespOk && target) {
            Server_Card *offer = zone(player, ZoneNames::STACK)->getCards().last();
            Command_CreateArrow arrow;
            arrow.set_start_player_id(player->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(offer->getId());
            arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrow.set_target_zone(target->getZone()->getName().toStdString());
            arrow.set_target_card_id(target->getId());
            GameEventStorage arrowGes;
            EXPECT_EQ(player->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
        }
        return code;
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

    static Response::ResponseCode answerPrompt(Server_Player *player, const QList<unsigned> &options = {})
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(player->getGame()->getPendingResolve()->promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Aims the spell @p spell on @p caster's stack at the player @p target (no card).
    static void aimAtPlayer(Server_Player *caster, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    /// Aims the spell @p spell on @p caster's stack at the card @p target.
    static Response::ResponseCode aimAtCard(Server_Player *caster, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdCreateArrow(cmd, rc, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(ValidSelectorSharesServerTest, SharesCreatureTypeWithEquippedAndAffectedX)
{
    startGame();
    Server_Card *bear1 = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *bear2 = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *wolf = put(players[0], QStringLiteral("Test Wolf"));
    Server_Card *shifter = put(players[0], QStringLiteral("Test Shifter"));
    Server_Card *banner = put(players[0], QStringLiteral("Test Banner"));
    Server_Card *pack = put(players[0], QStringLiteral("Test Pack"));
    ASSERT_TRUE(bear1 && bear2 && wolf && shifter && banner && pack);

    attach(players[0], banner, bear1);
    {
        GameEventStorage rges;
        game->recomputeStatics(rges);
    }

    // Banner pumps Creatures sharing a creature type with bear1 (Bear): bear1, bear2, shifter (+1/+1 each).
    // Pack adds +1/+1 for each Other creature sharing a creature type:
    //   bear1 shares with bear2 and shifter -> +2/+2 (plus +1/+1 from banner = 5/5)
    //   wolf shares only with shifter -> +1/+1 (3/3)
    //   shifter shares with bear1, bear2, wolf, pack -> +4/+4 (plus +1/+1 from banner = 7/7)
    EXPECT_EQ(bear1->getPT(), QStringLiteral("5/5"));
    EXPECT_EQ(bear2->getPT(), QStringLiteral("5/5"));
    EXPECT_EQ(wolf->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(shifter->getPT(), QStringLiteral("7/7"));

    // Move Pack away and test a face-down creature beside Banner alone: face-down has no creature types (2/2).
    {
        CardToMove move;
        move.set_card_id(pack->getId());
        GameEventStorage mges;
        ASSERT_EQ(players[0]->moveCard(mges, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    Server_Card *faceDown = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(faceDown, nullptr);
    faceDown->setFaceDown(true);
    {
        GameEventStorage rges;
        game->recomputeStatics(rges);
    }
    EXPECT_EQ(bear1->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(faceDown->getPT(), QStringLiteral("2/2"));
}

TEST_F(ValidSelectorSharesServerTest, SharesNameWithNonTokenBlocksCastAndSparesNamelessAndTokens)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Market")), nullptr);
    Server_Card *faceDownBear = put(players[0], QStringLiteral("Test Bear"));
    faceDownBear->setFaceDown(true);
    Server_Card *tokenBear = put(players[0], QStringLiteral("Test Bear"));
    tokenBear->setDestroyOnZoneChange(true);
    Server_Card *handBear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_TRUE(handBear && faceDownBear && tokenBear);

    // Neither a face-down card (CR 201.2) nor a token triggers CantBeCast for `sharesNameWith NonToken`.
    GameEventStorage ges;
    EXPECT_EQ(castAndPay(players[0], handBear, ges), Response::RespOk);

    // Move handBear from stack to battlefield so it becomes a real nontoken Test Bear and stack is empty.
    {
        GameCommand moveCmd;
        auto *move = moveCmd.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(players[0]->getPlayerId());
        move->set_start_zone(ZoneNames::STACK);
        move->set_target_player_id(players[0]->getPlayerId());
        move->set_target_zone(ZoneNames::TABLE);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(handBear->getId());
        ResponseContainer rc(0);
        GameEventStorage mges;
        ASSERT_EQ(players[0]->processGameCommand(moveCmd, rc, mges), Response::RespOk);
    }
    Server_Card *secondBear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_NE(secondBear, nullptr);
    GameEventStorage blocked;
    EXPECT_EQ(castAndPay(players[0], secondBear, blocked), Response::RespContextError);
}

TEST_F(ValidSelectorSharesServerTest, DoesNotShareNameWithOtherYourBattlefieldAndUndo)
{
    startGame();
    Server_Card *copier = put(players[0], QStringLiteral("Test Copier"));
    Server_Card *uniqueEnch = put(players[0], QStringLiteral("Test Charm"));
    Server_Card *dup1 = put(players[0], QStringLiteral("Test Market"));
    Server_Card *dup2 = put(players[0], QStringLiteral("Test Market"));
    ASSERT_TRUE(copier && uniqueEnch && dup1 && dup2);

    // dup1 shares a name with dup2 (another permanent you control) -> illegal target on resolve.
    GameEventStorage bad;
    ASSERT_EQ(activate(players[0], copier, 0, bad, dup1), Response::RespOk);
    Server_Card *badOffer = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage badRes;
    EXPECT_NE(resolve(players[0], badOffer, badRes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 4);

    // uniqueEnch does not share a name with any other permanent you control -> legal, copies, and undoable.
    GameEventStorage good;
    ASSERT_EQ(activate(players[0], copier, 0, good, uniqueEnch), Response::RespOk);
    Server_Card *offer = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], offer, res), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 5);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 4);
}

TEST_F(ValidSelectorSharesServerTest, YourGraveyardAndRoomYouCtrlSearch)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Kindred"), ZoneNames::GRAVE), nullptr);
    Server_Card *seeker = put(players[0], QStringLiteral("Test Seeker"), ZoneNames::STACK);
    ASSERT_NE(seeker, nullptr);
    GameEventStorage seekRes;
    ASSERT_EQ(resolve(players[0], seeker, seekRes), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    ASSERT_EQ(answerPrompt(players[0], {0}), Response::RespOk);

    Server_Card *roomOnTable = put(players[0], QStringLiteral("Test Left // Test Right"));
    ASSERT_NE(roomOnTable, nullptr);
    roomOnTable->setUnlockedDoors({QStringLiteral("Test Left")});

    Server_Card *roomSeeker = put(players[0], QStringLiteral("Test Room Seeker"), ZoneNames::STACK);
    ASSERT_NE(roomSeeker, nullptr);
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], roomSeeker, res), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // Library has both "Test Left // Test Right" and "Test Other Left // Test Other Right".
    // Only "Test Other Left // Test Other Right" does not share a name with unlocked "Test Left" -> 1 option.
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    ASSERT_EQ(answerPrompt(players[0], {0}), Response::RespOk);
    bool foundOtherRoom = false;
    for (const Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (c->getName() == QStringLiteral("Test Other Left // Test Other Right")) {
            foundOtherRoom = true;
        }
    }
    EXPECT_TRUE(foundOtherRoom);
}

TEST_F(ValidSelectorSharesServerTest, PeekAndRevealMatchesKindredCreatureSubtypeAndManualRefRefuses)
{
    startGame();
    // Put Test Kindred (Kindred Sorcery Bear) on top of library (index 0) and Test Peek (Bear) on table.
    Server_Card *peek = put(players[0], QStringLiteral("Test Peek"));
    Server_Card *kindred = put(players[0], QStringLiteral("Test Kindred"), ZoneNames::HAND);
    ASSERT_TRUE(peek && kindred);
    kindred = put(players[0], QStringLiteral("Test Kindred"), ZoneNames::DECK);
    ASSERT_NE(kindred, nullptr);

    GameEventStorage act;
    ASSERT_EQ(activate(players[0], peek, 0, act), Response::RespOk);
    Server_Card *offer = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], offer, res), Response::RespOk);
    EXPECT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage peekDone;
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(game->getPendingResolve()->promptId);
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, peekDone), Response::RespOk);
    }
    bool sawKindred = false;
    for (const auto *item : peekDone.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::LIBRARY_LOOKED) {
            sawKindred = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason())
                             .contains(QStringLiteral("Test Kindred"));
        }
    }
    EXPECT_TRUE(sawKindred);

    // Unsupported reference (`sharesNameWith Targeted`) refuses cleanly without mutating the battlefield.
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *manual = put(players[0], QStringLiteral("Test Manual Ref"), ZoneNames::STACK);
    ASSERT_TRUE(bear && manual);
    GameEventStorage refused;
    EXPECT_EQ(resolve(players[0], manual, refused), Response::RespContextError);
    EXPECT_FALSE(noticeText(refused).isEmpty());
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
}

TEST_F(ValidSelectorSharesServerTest, GreatestPowerTargetsOnlyTheBiggestCreature)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *beast = put(players[1], QStringLiteral("Test Beast"));
    ASSERT_TRUE(bear && beast);
    // The 2/2 is not the greatest: its target is never legal, so the resolve refuses and nothing moves.
    Server_Card *miss = put(players[0], QStringLiteral("Test Topple"), ZoneNames::STACK);
    ASSERT_NE(miss, nullptr);
    ASSERT_EQ(aimAtCard(players[0], miss, bear), Response::RespOk);
    GameEventStorage refused;
    EXPECT_NE(resolve(players[0], miss, refused), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    // The 4/4 is.
    Server_Card *hit = put(players[0], QStringLiteral("Test Topple"), ZoneNames::STACK);
    ASSERT_NE(hit, nullptr);
    ASSERT_EQ(aimAtCard(players[0], hit, beast), Response::RespOk);
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], hit, res), Response::RespOk);
    EXPECT_NE(zone(players[1], ZoneNames::EXILE)->getCard(beast->getId()), nullptr);
}

TEST_F(ValidSelectorSharesServerTest, GreatestPowerControlledByYouIgnoresOpponentsCreatures)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *beast = put(players[0], QStringLiteral("Test Beast"));
    Server_Card *rival = put(players[1], QStringLiteral("Test Beast"));
    ASSERT_TRUE(bear && beast && rival);
    // Your 2/2 loses to your 4/4; the opponent's 4/4 is not in the compared set.
    Server_Card *miss = put(players[0], QStringLiteral("Test Triumph"), ZoneNames::STACK);
    ASSERT_NE(miss, nullptr);
    ASSERT_EQ(aimAtCard(players[0], miss, bear), Response::RespOk);
    GameEventStorage refused;
    EXPECT_NE(resolve(players[0], miss, refused), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("+1/+1"))), 0);
    Server_Card *hit = put(players[0], QStringLiteral("Test Triumph"), ZoneNames::STACK);
    ASSERT_NE(hit, nullptr);
    ASSERT_EQ(aimAtCard(players[0], hit, beast), Response::RespOk);
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], hit, res), Response::RespOk);
    EXPECT_EQ(beast->getCounter(beast->counterIdForType(QStringLiteral("+1/+1"))), 1);
}

TEST_F(ValidSelectorSharesServerTest, LeastPowerTargetsOnlyTheSmallestCreature)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *beast = put(players[1], QStringLiteral("Test Beast"));
    ASSERT_TRUE(bear && beast);
    // The 4/4 is not the least: its target is never legal, so the resolve refuses and nothing moves.
    Server_Card *miss = put(players[0], QStringLiteral("Test Weak Topple"), ZoneNames::STACK);
    ASSERT_NE(miss, nullptr);
    ASSERT_EQ(aimAtCard(players[0], miss, beast), Response::RespOk);
    GameEventStorage refused;
    EXPECT_NE(resolve(players[0], miss, refused), Response::RespOk);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(beast->getId()), nullptr);
    // The 2/2 is (a tie for the least matches too).
    Server_Card *hit = put(players[0], QStringLiteral("Test Weak Topple"), ZoneNames::STACK);
    ASSERT_NE(hit, nullptr);
    ASSERT_EQ(aimAtCard(players[0], hit, bear), Response::RespOk);
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], hit, res), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(bear->getId()), nullptr);
}

TEST_F(ValidSelectorSharesServerTest, MostProminentColorReadsTheBoard)
{
    startGame();
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_TRUE(bear);
    // No coloured permanent: blue is not a most prominent colour, so the target is never legal.
    Server_Card *miss = put(players[0], QStringLiteral("Test Blue Hunt"), ZoneNames::STACK);
    ASSERT_NE(miss, nullptr);
    ASSERT_EQ(aimAtCard(players[0], miss, bear), Response::RespOk);
    GameEventStorage refused;
    EXPECT_NE(resolve(players[0], miss, refused), Response::RespOk);
    // One blue permanent makes blue the most prominent colour.
    Server_Card *blue = put(players[0], QStringLiteral("Test Blue Bear"));
    ASSERT_TRUE(blue);
    Server_Card *hit = put(players[0], QStringLiteral("Test Blue Hunt"), ZoneNames::STACK);
    ASSERT_NE(hit, nullptr);
    ASSERT_EQ(aimAtCard(players[0], hit, blue), Response::RespOk);
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], hit, res), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::EXILE)->getCard(blue->getId()), nullptr);
}

TEST_F(ValidSelectorSharesServerTest, SharesCMCWithImprintedReadsTheSource)
{
    startGame();
    Server_Card *source = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *imprint = put(players[0], QStringLiteral("Test Bear"));     // mana value 0
    Server_Card *costed = put(players[0], QStringLiteral("Test Blue Bear")); // mana value 2
    ASSERT_TRUE(source && imprint && costed);
    source->setImprintedCards({imprint});
    const rules::ValidSelector selector = rules::ValidSelector::parse(QStringLiteral("Card.SharesCMCWith Imprinted"));
    ASSERT_TRUE(selector.isSupported());
    EXPECT_EQ(selector.matches(serverrules::factsOf(server.library, imprint, true, false, false, source)),
              rules::Match::Yes);
    EXPECT_EQ(selector.matches(serverrules::factsOf(server.library, costed, true, false, false, source)),
              rules::Match::No);
}

TEST_F(ValidSelectorSharesServerTest, IsSuspectedReadsTheDesignationAndHidesAFaceDownOpponentsCard)
{
    startGame();
    Server_Card *suspected = put(players[0], QStringLiteral("Test Bear"));
    Server_Card *plain = put(players[0], QStringLiteral("Test Bear"));
    ASSERT_TRUE(suspected && plain);
    suspected->setSuspected(true);

    const auto match = [this](const char *selector, const Server_Card *card) {
        const bool mine = card->getZone() && card->getZone()->getPlayer() == players[0];
        return rules::ValidSelector::parse(QString::fromLatin1(selector))
            .matches(serverrules::factsOf(server.library, card, mine));
    };
    EXPECT_EQ(match("Creature.IsSuspected", suspected), rules::Match::Yes);
    EXPECT_EQ(match("Creature.IsSuspected", plain), rules::Match::No);
    EXPECT_EQ(match("Creature.!IsSuspected", suspected), rules::Match::No);
    EXPECT_EQ(match("Creature.!IsSuspected", plain), rules::Match::Yes);

    // A face-down permanent of another player is hidden: its state is Unknown, never a firm No.
    Server_Card *hidden = put(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(hidden, nullptr);
    hidden->setFaceDown(true);
    EXPECT_EQ(match("Creature.IsSuspected", hidden), rules::Match::Unknown);
    EXPECT_EQ(match("Creature.!IsSuspected", hidden), rules::Match::Unknown);
}

TEST_F(ValidSelectorSharesServerTest, AutomationOffDoesNotAutomate)
{
    startGame(false, false);
    ASSERT_NE(put(players[0], QStringLiteral("Test Kindred"), ZoneNames::GRAVE), nullptr);
    Server_Card *seeker = put(players[0], QStringLiteral("Test Seeker"), ZoneNames::STACK);
    ASSERT_NE(seeker, nullptr);
    GameEventStorage res;
    EXPECT_NE(resolve(players[0], seeker, res), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(ValidSelectorSharesServerTest, PlayerWithMoreLandsThanYouTargetResolves)
{
    startGame();
    ASSERT_NE(put(players[1], QStringLiteral("Test Field")), nullptr);
    ASSERT_NE(put(players[1], QStringLiteral("Test Field")), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Test Farmer"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aimAtPlayer(players[0], spell, players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(ValidSelectorSharesServerTest, PlayerWithMoreLandsThanYouRefusesAPlayerWithNoMoreLands)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Farmer"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aimAtPlayer(players[0], spell, players[2]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(ValidSelectorSharesServerTest, UnreadableLandCountsRefuseInsteadOfDroppingTheTarget)
{
    startGame();
    ASSERT_NE(put(players[1], QStringLiteral("Test Field")), nullptr);
    ASSERT_NE(put(players[1], QStringLiteral("Test Field")), nullptr);
    // A type-changing static makes every permanent's types unreadable: the count is Unknown, so the resolve refuses
    // with a reason instead of treating the target as having no more lands.
    ASSERT_NE(put(players[0], QStringLiteral("Test Moon")), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Test Farmer"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aimAtPlayer(players[0], spell, players[1]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(ValidSelectorSharesServerTest, ChoosePlayerOffersOnlyOpponentsWithMoreLands)
{
    startGame();
    ASSERT_NE(put(players[1], QStringLiteral("Test Field")), nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Test Chooser"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage res;
    ASSERT_EQ(resolve(players[0], spell, res), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1); // only player 1 controls more lands than the caster
    ASSERT_EQ(answerPrompt(players[0], {0}), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

TEST_F(ValidSelectorSharesServerTest, CantPlayLandStaticAppliesOnlyToOpponentsWithMoreLands)
{
    startGame();
    ASSERT_NE(put(players[0], QStringLiteral("Test Ward")), nullptr);
    // Nobody controls more lands than the Ward's controller yet: no restriction.
    EXPECT_EQ(serverrules::maxLandPlays(game, players[1]->getPlayerId()), 1);
    ASSERT_NE(put(players[1], QStringLiteral("Test Field")), nullptr);
    ASSERT_NE(put(players[1], QStringLiteral("Test Field")), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, players[0]->getPlayerId()), 1); // its controller is never restricted
    EXPECT_EQ(serverrules::maxLandPlays(game, players[1]->getPlayerId()), 0); // two lands against none
    EXPECT_EQ(serverrules::maxLandPlays(game, players[2]->getPlayerId()), 1); // no more lands than the controller
}

} // namespace
