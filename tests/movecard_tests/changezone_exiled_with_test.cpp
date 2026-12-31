/** @file changezone_exiled_with_test.cpp
 *  @brief EXILED-WITH: `Defined$ ExiledWith | Origin$ Exile`: the record an exile leaves, the return once the source
 * has left, undo, and the support check. Also `ManaReflected | Valid$ Defined.ExiledWith` reading that record (#2609).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_exile_by.h"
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
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"jailer",
     "Name:Test Jailer\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield\n"},
    {"blink",
     "Name:Test Blink\nManaCost:2 W\nTypes:Instant\n"
     "A:SP$ ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature | SubAbility$ DBDelay\n"
     "SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End Of Turn | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield\n"},
    {"pit", "Name:Test Pit\nTypes:Land\n"
            "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
            "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | TargetMin$ 0 | TargetMax$ 3 | "
            "ValidTgts$ Card\n"
            "A:AB$ Mana | Cost$ T | Produced$ C\n"
            "A:AB$ ManaReflected | Cost$ T | ColorOrType$ Color | Valid$ Defined.ExiledWith | ReflectProperty$ Is\n"},
    {"freeplay", "Name:Test Free Play\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ Play | Valid$ Card.YouOwn | ValidZone$ Exile | ValidSA$ Spell | WithoutManaCost$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Jailer", "main");
        deck.addCard("Test Blink", "main");
        deck.addCard("Test Pit", "main");
        deck.addCard("Test Free Play", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneExiledWithTest : public ::testing::Test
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

    /// Enters a Jailer and resolves its exile at @p target. Returns the Jailer.
    Server_Card *jail(Server_Card *target)
    {
        Server_Card *jailer = enter(players[0], "Test Jailer");
        Server_Card *offer = offerOn(players[0]);
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return jailer;
        }
        EXPECT_EQ(arrow(players[0], offer, target), Response::RespOk);
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);
        return jailer;
    }

    static void die(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::TABLE);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// Points every exiled-with record's address hints (the source and the first remembered card) at @p other, as when
    /// a freed object's address is taken by a later card. The serials still name the right cards.
    void staleHints(const Server_Card *other)
    {
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (entry.exiledWith) {
                auto &mutableEntry = const_cast<EffectStatic &>(entry);
                mutableEntry.sourceCard = other;
                if (!mutableEntry.remembered.isEmpty()) {
                    mutableEntry.remembered.first().card = other;
                }
            }
        }
    }

    /// Taps @p card's reflected ability (the second mana ability of Test Pit).
    static Response::ResponseCode tapReflected(Server_Player *player, const Server_Card *card)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, rc, ges);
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

    /// Enters a Pit and resolves its exile at @p target. Returns the Pit.
    Server_Card *pitExiling(Server_Card *target)
    {
        Server_Card *pit = enter(players[0], "Test Pit");
        Server_Card *offer = offerOn(players[0]);
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return pit;
        }
        EXPECT_EQ(arrow(players[0], offer, target), Response::RespOk);
        EXPECT_EQ(resolve(players[0], offer), Response::RespOk);
        return pit;
    }

    static void
    move(Server_Player *player, const Server_Card *card, const char *from, Server_Player *to, const char *zone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(zone);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    int count(int player, const char *zone) const
    {
        return players[player]->getZones().value(zone)->getCards().size();
    }
};

} // namespace

TEST_F(ChangeZoneExiledWithTest, ReflectedManaHasTheExiledCardsColourAndUndoes)
{
    startGame();
    Server_Card *pit = pitExiling(put(players[1], "Test Bear", ZoneNames::GRAVE));
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);

    ASSERT_EQ(tapReflected(players[0], pit), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_TRUE(pit->getTapped());

    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_FALSE(pit->getTapped());
}

TEST_F(ChangeZoneExiledWithTest, ReflectedManaIsGoneWhenTheExileIsUndone)
{
    startGame();
    Server_Card *pit = pitExiling(put(players[1], "Test Bear", ZoneNames::GRAVE));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    EXPECT_NE(tapReflected(players[0], pit), Response::RespOk);
}

TEST_F(ChangeZoneExiledWithTest, ReflectedManaFollowsTheSourceToAnotherController)
{
    startGame();
    Server_Card *pit = pitExiling(put(players[1], "Test Bear", ZoneNames::GRAVE));
    move(players[0], pit, ZoneNames::TABLE, players[1], ZoneNames::TABLE);
    ASSERT_EQ(pit->getZone()->getPlayer(), players[1]);

    ASSERT_EQ(tapReflected(players[1], pit), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 1);
}

TEST_F(ChangeZoneExiledWithTest, ReflectedManaIsNotSharedWithAnotherSourceOfTheSameId)
{
    startGame();
    Server_Card *pit = pitExiling(put(players[1], "Test Bear", ZoneNames::GRAVE));
    Server_Card *other = enter(players[1], "Test Pit");
    // Card ids are only unique per player: give the second Pit the first one's. It entered the same way, so its
    // zone-change count matches too.
    ASSERT_EQ(other->getZoneChanges(), pit->getZoneChanges());
    other->setId(pit->getId());
    EXPECT_NE(tapReflected(players[1], other), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 0);
}

// #4660: a record whose address hint points at another Pit (a freed token's address taken by a later card) is still the
// first Pit's: the second Pit, with the same id and zone-change count, gets nothing from it.
TEST_F(ChangeZoneExiledWithTest, ReflectedManaIgnoresARecordWhoseAddressHintNowHoldsAnotherCard)
{
    startGame();
    Server_Card *pit = pitExiling(put(players[1], "Test Bear", ZoneNames::GRAVE));
    Server_Card *other = enter(players[1], "Test Pit");
    ASSERT_EQ(other->getZoneChanges(), pit->getZoneChanges());
    other->setId(pit->getId());
    staleHints(other);
    EXPECT_NE(tapReflected(players[1], other), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 0);
}

// #4660: casting an exiled card saves its record for an undo even when the record's address hint is stale.
TEST_F(ChangeZoneExiledWithTest, CastingACardWhoseRecordHintIsStaleStillSavesTheRecordForUndo)
{
    startGame();
    Server_Card *pit = pitExiling(put(players[0], "Test Bear", ZoneNames::GRAVE));
    Server_Card *other = enter(players[0], "Test Pit");
    const quintptr serial = pit->getSerial();
    staleHints(other);
    Server_Card *freePlay = put(players[0], "Test Free Play", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], freePlay), Response::RespOk);
    GameEventStorage pruneGes;
    game->recomputeStatics(pruneGes);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    int records = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.exiledWith) {
            ++records;
            EXPECT_EQ(entry.sourceSerial, serial);
        }
    }
    EXPECT_EQ(records, 1);
}

// #4660: the exile link of a card is found by its serial when the record's address hint is stale.
TEST_F(ChangeZoneExiledWithTest, TheLinkOfAnExiledCardIsFoundWhenTheRecordsAddressHintIsStale)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *pit = pitExiling(bear);
    Server_Card *other = enter(players[0], "Test Pit");
    staleHints(other);
    ASSERT_EQ(bear->getZone()->getName(), ZoneNames::EXILE);
    const std::optional<exileby::Link> link = exileby::linkOf(game, bear);
    ASSERT_TRUE(link.has_value());
    EXPECT_EQ(link->cardId, pit->getId());
}

// #4660: undoing the cast of an exiled card puts its exiled-with record back with the source's serial, even though the
// source (a token, here simulated by deleting the card) no longer exists to read it off.
TEST_F(ChangeZoneExiledWithTest, UndoingACastRestoresTheRecordsSourceSerial)
{
    startGame();
    Server_Card *pit = pitExiling(put(players[0], "Test Bear", ZoneNames::GRAVE));
    const quintptr serial = pit->getSerial();
    ASSERT_NE(serial, 0u);
    Server_Card *freePlay = put(players[0], "Test Free Play", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], freePlay), Response::RespOk);
    GameEventStorage pruneGes;
    game->recomputeStatics(pruneGes); // the end of the command: the cast card left exile, so its record is dropped
    for (const EffectStatic &entry : game->getEffectStatics()) {
        ASSERT_FALSE(entry.exiledWith) << "casting the card out of exile drops its record";
    }
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_GE(table->removeCard(pit), 0);
    delete pit;
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    int records = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.exiledWith) {
            ++records;
            EXPECT_EQ(entry.sourceSerial, serial);
        }
    }
    EXPECT_EQ(records, 1);
}

TEST_F(ChangeZoneExiledWithTest, ReflectedManaIsNotKeptByASourceThatLeftAndReturned)
{
    startGame();
    Server_Card *pit = pitExiling(put(players[1], "Test Bear", ZoneNames::GRAVE));
    die(players[0], pit);
    move(players[0], players[0]->getZones().value(ZoneNames::GRAVE)->getCards().last(), ZoneNames::GRAVE, players[0],
         ZoneNames::TABLE);
    Server_Card *back = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(back->getName(), QString("Test Pit"));
    EXPECT_NE(tapReflected(players[0], back), Response::RespOk);
}

TEST_F(ChangeZoneExiledWithTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) { return checkAbilityLink(ScriptAbility::parse(line)); };
    EXPECT_EQ(reasons("DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Hand"), QStringList{});
    EXPECT_EQ(
        reasons("DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield | Tapped$ True | "
                "GainControl$ True"),
        QStringList{});
    EXPECT_FALSE(reasons("DB$ ChangeZone | Defined$ ExiledWith | Origin$ Graveyard | Destination$ Hand").isEmpty());
    EXPECT_FALSE(reasons("DB$ Destroy | Defined$ ExiledWith").isEmpty());
}

TEST_F(ChangeZoneExiledWithTest, TheExiledCardReturnsWhenTheSourceLeavesAndThatUndoes)
{
    startGame();
    Server_Card *jailer = jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_TRUE(game->getEffectStatics().first().exiledWith);

    die(players[0], jailer);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 0);
}

TEST_F(ChangeZoneExiledWithTest, UndoOfTheExileDropsTheRecord)
{
    startGame();
    jail(put(players[1], "Test Bear", ZoneNames::TABLE));
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
}

TEST_F(ChangeZoneExiledWithTest, WithNoRecordTheReturnStaysManual)
{
    startGame();
    Server_Card *jailer = enter(players[0], "Test Jailer");
    Server_Card *entry = offerOn(players[0]);
    ASSERT_NE(entry, nullptr);
    CardToMove drop;
    drop.set_card_id(entry->getId());
    GameEventStorage ges;
    players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::STACK), {&drop},
                         players[0]->getZones().value(ZoneNames::GRAVE), 0, 0);
    put(players[1], "Test Bear", ZoneNames::EXILE);
    die(players[0], jailer);
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    EXPECT_NE(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::EXILE), 1);
}

TEST_F(ChangeZoneExiledWithTest, ASpellsExileAllIsRecordedForItsDelayedReturn)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *blink = put(players[0], "Test Blink", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], blink), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(count(2, ZoneNames::EXILE), 1);
    int records = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        records += entry.exiledWith ? 1 : 0;
    }
    EXPECT_EQ(records, 2);

    game->setActivePhase(10); // the end step
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(count(2, ZoneNames::TABLE), 1);
}

TEST_F(ChangeZoneExiledWithTest, UndoOfASpellsExileAllDropsTheRecords)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *blink = put(players[0], "Test Blink", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], blink), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getEffectStatics().size(), 0);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
}

TEST_F(ChangeZoneExiledWithTest, DestroyedTokenSpellCopyStillReturnsExiledCards)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *blink = put(players[0], "Test Blink", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], blink), Response::RespOk);
    ASSERT_EQ(count(1, ZoneNames::EXILE), 1);
    ASSERT_EQ(count(2, ZoneNames::EXILE), 1);

    game->setActivePhase(10); // the end step
    Server_Card *offer = offerOn(players[0]);
    ASSERT_NE(offer, nullptr);

    // Destroy the source object before the delayed offer resolves so EffectStatic::sourceCard dangles.
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    ASSERT_NE(grave, nullptr);
    ASSERT_GE(grave->removeCard(blink), 0);
    delete blink;

    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(count(1, ZoneNames::TABLE), 1);
    EXPECT_EQ(count(2, ZoneNames::TABLE), 1);
}
