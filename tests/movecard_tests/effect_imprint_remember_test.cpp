/** @file effect_imprint_remember_test.cpp
 *  @brief CE5: ImprintCards together with RememberObjects on one Effect.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    // CE5: remembers its target and itself, imprints itself; the source is exiled from hand by hand (its cost).
    {"outlaw", "Name:Test Outlaw\nManaCost:3\nTypes:Creature Test\nPT:1/1\n"
               "A:AB$ Effect | Cost$ ExileFromHand<1/CARDNAME> | ActivationZone$ Hand | ValidTgts$ Creature | "
               "RememberObjects$ Targeted & Self | StaticAbilities$ Pump,Play | ImprintCards$ Self | "
               "Duration$ Permanent | ForgetOnMoved$ Exile\n"
               "SVar:Pump:Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Card.IsRemembered+!IsImprinted | "
               "AddPower$ 2\n"
               "SVar:Play:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsImprinted+IsRemembered | "
               "AffectedZone$ Exile | Secondary$ True\n"},
    // CE5: both sets from one target; each static reads its own.
    {"mark", "Name:Test Mark\nManaCost:1\nTypes:Instant\n"
             "A:SP$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ImprintCards$ ThisTargetedCard | "
             "StaticAbilities$ Both | Duration$ Permanent\n"
             "SVar:Both:Mode$ Continuous | Affected$ Card.IsImprinted+IsRemembered | AddPower$ 3\n"},
    // CE5: imprints a creature of its own that the target doesn't share.
    {"brand", "Name:Test Brand\nManaCost:1\nTypes:Instant\n"
              "A:SP$ Effect | ValidTgts$ Creature | ImprintCards$ ThisTargetedCard | StaticAbilities$ Imp | "
              "Duration$ Permanent\n"
              "SVar:Imp:Mode$ Continuous | Affected$ Card.IsImprinted | AddPower$ 1\n"},
    // CE5: a Prevent$ True line reading the imprinted creature (alone, then beside a remembered source).
    {"ward", "Name:Test Ward\nManaCost:1\nTypes:Instant\n"
             "A:SP$ Effect | ValidTgts$ Creature | ImprintCards$ ThisTargetedCard | ReplacementEffects$ Guard\n"
             "SVar:Guard:Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsImprinted\n"},
    {"duo", "Name:Test Duo\nManaCost:1\nTypes:Instant\n"
            "A:SP$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ImprintCards$ ThisTargetedCard | "
            "ReplacementEffects$ Guard\n"
            "SVar:Guard:Event$ DamageDone | Prevent$ True | ValidTarget$ Creature.IsImprinted+IsRemembered\n"},
    {"spark", "Name:Test Spark\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"},
    // MILL-IMPRINT: a Mill that keeps what it mills on its source, and a permanent whose second ability reads them
    // back with Defined$ Imprinted.
    {"miller", "Name:Test Miller\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mill | Cost$ 0 | NumCards$ 2 | Defined$ You | Imprint$ True\n"},
    {"reclaimer", "Name:Test Reclaimer\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ Mill | Cost$ 0 | NumCards$ 2 | Defined$ You | Imprint$ True\n"
                  "A:AB$ ChangeZone | Cost$ 0 | Defined$ Imprinted | Origin$ Graveyard | Destination$ Hand\n"},
    // T8-799: mill, then a graveyard-or-exile pick among the imprinted lands, then a counter gated on the pick.
    {"prowler", "Name:Test Prowler\nManaCost:2\nTypes:Artifact\n"
                "A:AB$ Mill | Cost$ 0 | NumCards$ 100 | Defined$ You | Imprint$ True | SubAbility$ DBPick\n"
                "SVar:DBPick:DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | "
                "ChangeType$ Land.YouOwn+IsImprinted | RememberChanged$ True | Hidden$ True | Mandatory$ True | "
                "SubAbility$ DBCounter\n"
                "SVar:DBCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
                "ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionCompare$ GE1 | "
                "SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"},
    {"plains", "Name:Test Plains\nManaCost:\nTypes:Basic Land Plains\n"},
    // The Rest in Peace shapes: a milled card replaced into exile still counts, one put into a hand does not.
    {"voidstone",
     "Name:Test Voidstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Exiled\n"
     "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"handstone",
     "Name:Test Handstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Moved\n"
     "SVar:Moved:DB$ ChangeZone | Origin$ All | Destination$ Hand | Defined$ ReplacedCard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 18; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test Outlaw",  "Test Outlaw", "Test Mark",   "Test Mark",      "Test Brand",     "Test Brand",
          "Test Ward",    "Test Ward",   "Test Duo",    "Test Duo",       "Test Spark",     "Test Spark",
          "Test Spark",   "Test Spark",  "Test Miller", "Test Reclaimer", "Test Voidstone", "Test Handstone",
          "Test Prowler", "Test Plains", "Test Plains"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectImprintRememberTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                return QString::fromStdString(notice.reason());
            }
        }
        return {};
    }

    static Server_Card *move(Server_Player *player, Server_Card *card, const char *to)
    {
        const Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(player, to)->getCards();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, const_cast<Server_CardZone *>(from), {&move}, zone(player, to), 0, 0),
                  Response::RespOk);
        for (Server_Card *moved : zone(player, to)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(from->getZone()->getName().toStdString());
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(to->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(to->getZone()->getName().toStdString());
        cmd.set_target_card_id(to->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    Server_Card *stackTop() const
    {
        const QList<Server_Card *> cards = zone(players[0], ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    Response::ResponseCode activateFromHand(Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(ZoneNames::HAND);
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode activateFromTable(Server_Card *card, int ability = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_ability_index(ability);
        cmd.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdActivateAbility(cmd, rc, ges);
    }

    const EffectStatic *onlyEffect() const
    {
        return game->getEffectStatics().size() == 1 ? &game->getEffectStatics().first() : nullptr;
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
};

TEST_F(EffectImprintRememberTest, ImprintingTargetAndRememberingItTogetherKeepsTwoSets)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    const EffectStatic *entry = onlyEffect();
    ASSERT_NE(entry, nullptr) << noticeText(ges).toStdString();
    EXPECT_TRUE(entry->remembers);
    EXPECT_TRUE(entry->imprints);
    ASSERT_EQ(entry->remembered.size(), 1);
    ASSERT_EQ(entry->imprinted.size(), 1);
    EXPECT_EQ(entry->remembered.first().card, mine);
    EXPECT_EQ(entry->imprinted.first().card, mine);
    recompute();
    EXPECT_EQ(mine->getPT(), QString("5/2")); // a card in both sets matches `IsImprinted+IsRemembered`
    EXPECT_EQ(other->getPT(), QString("2/2"));
    // One undo takes both sets away.
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    recompute();
    EXPECT_EQ(mine->getPT(), QString("2/2"));
}

TEST_F(EffectImprintRememberTest, ImprintAloneStillReadsOnlyImprintedCards)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Brand", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    const EffectStatic *entry = onlyEffect();
    ASSERT_NE(entry, nullptr);
    EXPECT_TRUE(entry->imprints);
    EXPECT_FALSE(entry->remembers);
    EXPECT_TRUE(entry->remembered.isEmpty());
    EXPECT_EQ(entry->imprinted.size(), 1);
    recompute();
    EXPECT_EQ(mine->getPT(), QString("3/2"));
    EXPECT_EQ(other->getPT(), QString("2/2"));
}

TEST_F(EffectImprintRememberTest, ExiledSourceIsImprintedAndRememberedBesideItsTarget)
{
    startGame();
    Server_Card *target = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *outlaw = put(players[0], "Test Outlaw", ZoneNames::HAND);
    ASSERT_NE(outlaw, nullptr);
    ASSERT_EQ(activateFromHand(outlaw), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_NE(token, nullptr);
    Server_Card *exiled = move(players[0], outlaw, ZoneNames::EXILE); // the cost
    ASSERT_NE(exiled, nullptr);
    ASSERT_EQ(arrow(players[0], token, target), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << noticeText(ges).toStdString();
    const EffectStatic *entry = onlyEffect();
    ASSERT_NE(entry, nullptr) << noticeText(ges).toStdString();
    ASSERT_EQ(entry->remembered.size(), 2);
    ASSERT_EQ(entry->imprinted.size(), 1);
    EXPECT_EQ(entry->imprinted.first().card, exiled);
    EXPECT_EQ(entry->imprinted.first().zone, QString(ZoneNames::EXILE));
    recompute();
    EXPECT_EQ(target->getPT(), QString("4/2")); // remembered and not imprinted
    EXPECT_EQ(other->getPT(), QString("2/2"));
    // The exiled source may be played; the target is not in exile, so it gets no permission.
    EXPECT_EQ(game->getPlayBook().all().size(), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_TRUE(game->getPlayBook().all().isEmpty());
}

TEST_F(EffectImprintRememberTest, ForgetOnMovedWatchesTheRememberedSetOnly)
{
    startGame();
    Server_Card *target = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *outlaw = put(players[0], "Test Outlaw", ZoneNames::HAND);
    ASSERT_EQ(activateFromHand(outlaw), Response::RespOk);
    Server_Card *token = stackTop();
    Server_Card *exiled = move(players[0], outlaw, ZoneNames::EXILE);
    ASSERT_EQ(arrow(players[0], token, target), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(onlyEffect(), nullptr);
    // The source leaves exile: it is forgotten from the remembered set; the imprinted record is not pruned.
    Server_Card *back = move(players[0], exiled, ZoneNames::HAND);
    ASSERT_NE(back, nullptr);
    game->pruneEffectStatics(ges);
    const EffectStatic *entry = onlyEffect();
    ASSERT_NE(entry, nullptr);
    ASSERT_EQ(entry->remembered.size(), 1);
    EXPECT_EQ(entry->remembered.first().card, target);
    EXPECT_EQ(entry->imprinted.size(), 1);
    recompute();
    EXPECT_EQ(target->getPT(), QString("4/2")); // the bear is still remembered and no longer imprinted
}

TEST_F(EffectImprintRememberTest, SourceNotWhereTheEffectCanNameItStaysManual)
{
    startGame();
    Server_Card *target = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *outlaw = put(players[0], "Test Outlaw", ZoneNames::HAND);
    ASSERT_EQ(activateFromHand(outlaw), Response::RespOk);
    Server_Card *token = stackTop();
    ASSERT_EQ(arrow(players[0], token, target), Response::RespOk);
    GameEventStorage ges;            // the cost was never paid: the source is still in hand
    resolve(players[0], token, ges); // refused: nothing is automated
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_FALSE(noticeText(ges).isEmpty());
    recompute();
    EXPECT_EQ(target->getPT(), QString("2/2"));
}

TEST_F(EffectImprintRememberTest, PreventLineReadsTheImprintedCardAndUndoRestoresDamage)
{
    startGame();
    Server_Card *guarded = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ward = put(players[0], "Test Ward", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], ward, guarded), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ward, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(onlyEffect(), nullptr) << noticeText(ges).toStdString();
    EXPECT_FALSE(onlyEffect()->remembers);
    ASSERT_EQ(onlyEffect()->imprinted.size(), 1);
    for (Server_Card *target : {guarded, other}) {
        Server_Card *bolt = put(players[0], "Test Spark", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], bolt, target), Response::RespOk);
        GameEventStorage boltGes;
        ASSERT_EQ(resolve(players[0], bolt, boltGes), Response::RespOk) << noticeText(boltGes).toStdString();
    }
    EXPECT_EQ(guarded->getDamage(), 0);
    EXPECT_EQ(other->getDamage(), 1);
}

TEST_F(EffectImprintRememberTest, PreventLineNeedsTheCardInBothSetsAndUndoDropsIt)
{
    startGame();
    Server_Card *guarded = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *duo = put(players[0], "Test Duo", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], duo, guarded), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], duo, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_NE(onlyEffect(), nullptr) << noticeText(ges).toStdString();
    EXPECT_EQ(onlyEffect()->remembered.size(), 1);
    EXPECT_EQ(onlyEffect()->imprinted.size(), 1);
    Server_Card *bolt = put(players[0], "Test Spark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, guarded), Response::RespOk);
    GameEventStorage boltGes;
    ASSERT_EQ(resolve(players[0], bolt, boltGes), Response::RespOk) << noticeText(boltGes).toStdString();
    EXPECT_EQ(guarded->getDamage(), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk); // undoes the bolt
    EXPECT_EQ(guarded->getDamage(), 0);
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk); // undoes the effect
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    Server_Card *bolt2 = put(players[0], "Test Spark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt2, guarded), Response::RespOk);
    GameEventStorage boltGes2;
    ASSERT_EQ(resolve(players[0], bolt2, boltGes2), Response::RespOk);
    EXPECT_EQ(guarded->getDamage(), 1);
}

TEST_F(EffectImprintRememberTest, MillImprintKeepsTheMilledCardsOnTheSource)
{
    startGame();
    Server_Card *miller = put(players[0], "Test Miller", ZoneNames::TABLE);
    ASSERT_NE(miller, nullptr);
    const QList<Server_Card *> top = zone(players[0], ZoneNames::DECK)->getCards().mid(0, 2);
    ASSERT_EQ(top.size(), 2);
    ASSERT_EQ(activateFromTable(miller), Response::RespOk);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2);
    // Not merely remembered for this resolve: the milled cards are the source's imprinted cards afterwards.
    EXPECT_EQ(miller->getImprintedCards(), top);
}

TEST_F(EffectImprintRememberTest, MillImprintIsReadByALaterDefinedImprintedLink)
{
    startGame();
    Server_Card *reclaimer = put(players[0], "Test Reclaimer", ZoneNames::TABLE);
    ASSERT_NE(reclaimer, nullptr);
    const QList<Server_Card *> top = zone(players[0], ZoneNames::DECK)->getCards().mid(0, 2);
    ASSERT_EQ(top.size(), 2);
    ASSERT_EQ(activateFromTable(reclaimer, 0), Response::RespOk);
    Server_Card *mill = stackTop();
    ASSERT_NE(mill, nullptr);
    GameEventStorage millGes;
    ASSERT_EQ(resolve(players[0], mill, millGes), Response::RespOk) << noticeText(millGes).toStdString();
    ASSERT_EQ(reclaimer->getImprintedCards(), top);
    // The second ability's `Defined$ Imprinted` link reads the cards the Mill kept on the source.
    ASSERT_EQ(activateFromTable(reclaimer, 1), Response::RespOk);
    Server_Card *returner = stackTop();
    ASSERT_NE(returner, nullptr);
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    const int handBefore = hand->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], returner, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(hand->getCards().size(), handBefore + 2);
    for (Server_Card *card : top) {
        EXPECT_TRUE(hand->getCards().contains(card));
    }
}

TEST_F(EffectImprintRememberTest, MillImprintKeepsACardRedirectedToExile)
{
    startGame();
    put(players[0], "Test Voidstone", ZoneNames::TABLE);
    Server_Card *miller = put(players[0], "Test Miller", ZoneNames::TABLE);
    ASSERT_NE(miller, nullptr);
    const QList<Server_Card *> top = zone(players[0], ZoneNames::DECK)->getCards().mid(0, 2);
    ASSERT_EQ(top.size(), 2);
    ASSERT_EQ(activateFromTable(miller), Response::RespOk);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << noticeText(ges).toStdString();
    for (Server_Card *card : top) {
        EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::EXILE));
    }
    // CR 701.17c: a milled card put into exile is still one the mill found.
    EXPECT_EQ(miller->getImprintedCards(), top);
}

TEST_F(EffectImprintRememberTest, MillImprintDropsACardRedirectedToHand)
{
    startGame();
    put(players[0], "Test Handstone", ZoneNames::TABLE);
    Server_Card *miller = put(players[0], "Test Miller", ZoneNames::TABLE);
    ASSERT_NE(miller, nullptr);
    const QList<Server_Card *> top = zone(players[0], ZoneNames::DECK)->getCards().mid(0, 2);
    ASSERT_EQ(top.size(), 2);
    ASSERT_EQ(activateFromTable(miller), Response::RespOk);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << noticeText(ges).toStdString();
    for (Server_Card *card : top) {
        EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::HAND));
    }
    // CR 701.17c: a card put into a hidden zone (a hand) is not one a later link can find as milled.
    EXPECT_TRUE(miller->getImprintedCards().isEmpty());
}

TEST_F(EffectImprintRememberTest, MillImprintUndoClearsTheSetAndRestoresTheLibrary)
{
    startGame();
    Server_Card *miller = put(players[0], "Test Miller", ZoneNames::TABLE);
    ASSERT_NE(miller, nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    const QList<Server_Card *> before = deck->getCards();
    ASSERT_EQ(activateFromTable(miller), Response::RespOk);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(miller->getImprintedCards().size(), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(miller->getImprintedCards().isEmpty());
    EXPECT_EQ(deck->getCards(), before);
}

TEST_F(EffectImprintRememberTest, MillImprintUndoAfterALaterLinkConsumedTheCards)
{
    startGame();
    Server_Card *reclaimer = put(players[0], "Test Reclaimer", ZoneNames::TABLE);
    ASSERT_NE(reclaimer, nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    const QList<Server_Card *> before = deck->getCards();
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    const int handBefore = hand->getCards().size();
    ASSERT_EQ(activateFromTable(reclaimer, 0), Response::RespOk);
    Server_Card *mill = stackTop();
    ASSERT_NE(mill, nullptr);
    GameEventStorage millGes;
    ASSERT_EQ(resolve(players[0], mill, millGes), Response::RespOk) << noticeText(millGes).toStdString();
    ASSERT_EQ(activateFromTable(reclaimer, 1), Response::RespOk);
    Server_Card *returner = stackTop();
    ASSERT_NE(returner, nullptr);
    GameEventStorage returnGes;
    ASSERT_EQ(resolve(players[0], returner, returnGes), Response::RespOk) << noticeText(returnGes).toStdString();
    ASSERT_EQ(hand->getCards().size(), handBefore + 2);
    // Undo the link that consumed the imprinted cards, then the mill: the set clears and the library comes back.
    GameEventStorage undoReturn;
    ASSERT_EQ(undoResolve(players[0], undoReturn), Response::RespOk);
    ASSERT_EQ(hand->getCards().size(), handBefore);
    GameEventStorage undoMill;
    ASSERT_EQ(undoResolve(players[0], undoMill), Response::RespOk);
    EXPECT_TRUE(reclaimer->getImprintedCards().isEmpty());
    EXPECT_EQ(deck->getCards(), before);
}

TEST_F(EffectImprintRememberTest, MillThenPickAnImprintedLandFromGraveyardOrExile)
{
    startGame();
    Server_Card *prowler = put(players[0], "Test Prowler", ZoneNames::TABLE);
    ASSERT_NE(prowler, nullptr);
    // One land already in the graveyard (not imprinted, so not a candidate), one in the library to be milled.
    ASSERT_NE(put(players[0], "Test Plains", ZoneNames::GRAVE), nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == QLatin1String("Test Plains")) {
            move(players[0], card, ZoneNames::DECK);
        }
    }
    int landsInDeck = 0;
    for (const Server_Card *card : deck->getCards()) {
        landsInDeck += card->getName() == QLatin1String("Test Plains") ? 1 : 0;
    }
    ASSERT_EQ(landsInDeck, 1);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(activateFromTable(prowler), Response::RespOk);
    Server_Card *ability = stackTop();
    ASSERT_NE(ability, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(noticeText(ges).indexOf(QLatin1String("by hand")), -1) << noticeText(ges).toStdString();
    // The one imprinted land came back to hand; the old graveyard land stayed.
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    int landsInGrave = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        landsInGrave += card->getName() == QLatin1String("Test Plains") ? 1 : 0;
    }
    EXPECT_EQ(landsInGrave, 1);
    // PutCounter's ConditionDefined$ Remembered saw the picked card.
    EXPECT_EQ(prowler->getCounter(prowler->counterIdForType(QStringLiteral("+1/+1"))), 1);
    // Undoing the resolve puts the land back, takes the counter away and clears the imprinted cards.
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(prowler->getCounter(prowler->counterIdForType(QStringLiteral("+1/+1"))), 0);
    EXPECT_TRUE(prowler->getImprintedCards().isEmpty());
}

} // namespace
