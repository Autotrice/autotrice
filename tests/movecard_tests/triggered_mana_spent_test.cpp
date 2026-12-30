/** @file triggered_mana_spent_test.cpp
 *  @brief `TriggeredCard$CastTotalManaSpent` under a SpellCast trigger: the total mana spent on the spell that set
 *         it off, unknown (so manual) when the server never charged it or the spell has left the stack. Scripts are
 *         made-up cards in Forge syntax.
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
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"conduit", "Name:Test Conduit\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | Execute$ TrigGain | "
                "TriggerZones$ Battlefield\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\nSVar:X:TriggeredCard$CastTotalManaSpent\n"},
    {"opus",
     "Name:Test Opus\nManaCost:1 R\nTypes:Creature Dwarf\nPT:1/3\n"
     "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$Compare Y GE5.3.1\n"
     "SVar:Y:TriggeredCard$CastTotalManaSpent\n"},
    // Molten-Core Maestro.
    {"maestro", "Name:Test Maestro\nManaCost:1 R\nTypes:Creature Goblin Bard\nPT:2/2\n"
                "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ "
                "Battlefield | Execute$ TrigPutCounter\n"
                "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
                "SubAbility$ DBMana\n"
                "SVar:DBMana:DB$ Mana | Produced$ R | Amount$ Y | ConditionCheckSVar$ X | ConditionSVarCompare$ GE5\n"
                "SVar:X:TriggeredCard$CastTotalManaSpent\nSVar:Y:Count$CardPower\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/3\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    // Toph, Greatest Earthbender: the ETB trigger reads what was spent to cast the permanent it became.
    {"earthbender", "Name:Test Earthbender\nManaCost:2 R G\nTypes:Creature Human\nPT:3/3\n"
                    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                    "Execute$ TrigGain\n"
                    "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
                    "SVar:X:Count$CastTotalManaSpent\n"},
    // Prossh, Skyraider of Kher: the spell's own cast trigger reads the spell still on the stack.
    {"skyraider", "Name:Test Skyraider\nManaCost:3 B R G\nTypes:Creature Dragon\nPT:5/5\n"
                  "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigGain\n"
                  "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
                  "SVar:X:Count$CastTotalManaSpent\n"},
    {"earthbender-treasure",
     "Name:Test Earthbender Treasure\nManaCost:2 R G\nTypes:Creature Human\nPT:3/3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
     "SVar:X:Count$CastTotalManaSpent Treasure\n"},
    {"skyraider-treasure", "Name:Test Skyraider Treasure\nManaCost:3 B R G\nTypes:Creature Dragon\nPT:5/5\n"
                           "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigGain\n"
                           "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
                           "SVar:X:Count$CastTotalManaSpent Treasure\n"},
    {"skyraider-kicked", "Name:Test Skyraider Kicked\nManaCost:3 B R G\nTypes:Creature Dragon\nPT:5/5\n"
                         "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigGain\n"
                         "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
                         "SVar:X:Count$Kicked.1.0\n"},
    // Tellah, Great Sage: a token, then a draw gate, a sacrifice gate and damage gate all on the mana spent.
    {"tellah",
     "Name:Test Tellah\nManaCost:3 U R\nTypes:Legendary Creature Human Wizard\nPT:3/3\n"
     "T:Mode$ SpellCast | ValidCard$ Card.nonCreature | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigToken | TriggerDescription$ Whenever you cast a noncreature spell, create a 1/1 colorless Hero "
     "creature token. If four or more mana was spent to cast that spell, draw two cards. If eight or more mana was "
     "spent to cast that spell, sacrifice NICKNAME and it deals that much damage to each opponent.\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ c_1_1_hero | TokenOwner$ You | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ 2 | ConditionCheckSVar$ X | ConditionSVarCompare$ GE4 | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | ConditionCheckSVar$ X | ConditionSVarCompare$ GE8 | SubAbility$ DBDealDamage\n"
     "SVar:DBDealDamage:DB$ DealDamage | NumDmg$ X | ConditionCheckSVar$ X | ConditionSVarCompare$ GE8 | "
     "Defined$ Opponent\n"
     "SVar:X:TriggeredCard$CastTotalManaSpent\n"},
    // Sea Gate Stormcaller's delayed SpellCast trigger: after the creature leaves and comes back, the trigger has
    // no source permanent and must not read the kick count of the spell that set it off.
    {"storm",
     "Name:Test Storm\nManaCost:U\nTypes:Creature Human\nPT:2/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigEffect\n"
     "SVar:TrigEffect:DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant,Sorcery | "
     "ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
     "SVar:X:Count$Kicked.2.1\n"},
    {"forest", "Name:Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Conduit", "Test Opus", "Test Maestro", "Test Bear", "Test Bolt", "Test Bolt",
                             "Test Earthbender", "Test Skyraider", "Test Earthbender Treasure",
                             "Test Skyraider Treasure", "Test Skyraider Kicked", "Test Storm", "Test Tellah"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggeredManaSpentTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("c_1_1_hero", "Name:Hero Token\nManaCost:no cost\nTypes:Creature Hero\nPT:1/1\n");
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// A client's Command_MoveCard of @p card from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to, int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        CardToMove *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        if (faceDown >= 0) {
            item->set_face_down(faceDown != 0);
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Draws @p name into @p player's hand and casts it.
    Response::ResponseCode cast(Server_Player *player, const QString &name, int faceDown = -1)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        return card ? moveCmd(player, card, ZoneNames::HAND, ZoneNames::STACK, faceDown) : Response::RespNameNotFound;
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

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }

    Server_Card *resolveOffer(GameEventStorage &ges)
    {
        Server_Card *offer = offers(players[0]).value(0);
        EXPECT_NE(offer, nullptr);
        if (offer) {
            Command_ResolveCard cmd;
            cmd.set_card_id(offer->getId());
            EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        }
        return offer;
    }

    int life() const
    {
        return players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// Tries to resolve player 0's one offered trigger; true when the server refused it (the effect stays manual) and
    /// changed no life.
    bool staysManual()
    {
        const int before = life();
        EXPECT_EQ(offers(players[0]).size(), 1);
        GameEventStorage ges;
        Command_ResolveCard cmd;
        cmd.set_card_id(offers(players[0]).value(0)->getId());
        const bool refused = players[0]->cmdResolveCard(cmd, rc, ges) != Response::RespOk;
        return refused && life() == before;
    }

    /// Resolves player 0's one offered trigger and returns the life it gained.
    int gained()
    {
        const int before = life();
        EXPECT_EQ(offers(players[0]).size(), 1);
        GameEventStorage ges;
        resolveOffer(ges);
        return life() - before;
    }
};

} // namespace

namespace
{
/// What CostPayer records: one count per type in WUBRGC order.
const QList<int> kSpent = {0, 0, 0, 1, 0, 2};
} // namespace

TEST_F(TriggeredManaSpentTest, GainsTheTotalManaSpentOnTheCastSpell)
{
    startGame();
    place(players[0], "Test Conduit", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    bolt->setManaSpent(kSpent);
    EXPECT_EQ(gained(), 3);
}

TEST_F(TriggeredManaSpentTest, ReadsItAfterThePermanentSpellResolved)
{
    startGame();
    place(players[0], "Test Conduit", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    bear->setManaSpent(kSpent);
    ASSERT_EQ(moveCmd(players[0], bear, ZoneNames::STACK, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(gained(), 3) << "a permanent keeps what was spent on it";
}

TEST_F(TriggeredManaSpentTest, StaysManualOnceTheSpellHasLeftForAGraveyard)
{
    startGame();
    place(players[0], "Test Conduit", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    bolt->setManaSpent(kSpent);
    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_TRUE(staysManual()) << "the number is gone with the spell, so it is never guessed";
}

TEST_F(TriggeredManaSpentTest, AManualCastLeavesItUnknownNotZero)
{
    startGame();
    place(players[0], "Test Conduit", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_TRUE(bolt->getManaSpent().isEmpty());
    EXPECT_TRUE(staysManual());
}

// Toph, Greatest Earthbender: the ETB trigger reads the mana spent on the permanent it became.
TEST_F(TriggeredManaSpentTest, AnETBTriggerReadsTheManaSpentToCastThePermanent)
{
    startGame();
    Server_Card *earthbender = place(players[0], "Test Earthbender", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], earthbender, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    earthbender->setManaSpent(kSpent);
    ASSERT_EQ(moveCmd(players[0], earthbender, ZoneNames::STACK, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(gained(), 3);
}

// Prossh, Skyraider of Kher: the spell's own cast trigger reads the cast spell while it is on the stack.
TEST_F(TriggeredManaSpentTest, ASpellsOwnCastTriggerReadsTheManaSpentOnTheSpell)
{
    startGame();
    Server_Card *skyraider = place(players[0], "Test Skyraider", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], skyraider, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    skyraider->setManaSpent(kSpent);
    EXPECT_EQ(gained(), 3);
}

TEST_F(TriggeredManaSpentTest, AManualCastLeavesTheETBTriggerAmountUnknown)
{
    startGame();
    Server_Card *earthbender = place(players[0], "Test Earthbender", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], earthbender, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_TRUE(earthbender->getManaSpent().isEmpty());
    ASSERT_EQ(moveCmd(players[0], earthbender, ZoneNames::STACK, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(staysManual());
}

TEST_F(TriggeredManaSpentTest, AManualCastLeavesTheCastTriggerAmountUnknown)
{
    startGame();
    Server_Card *skyraider = place(players[0], "Test Skyraider", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], skyraider, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_TRUE(skyraider->getManaSpent().isEmpty());
    EXPECT_TRUE(staysManual());
}

TEST_F(TriggeredManaSpentTest, CastTriggersReadTheManaProvenanceOfThePermanentOrSpell)
{
    startGame();
    Server_Card *earthbender = place(players[0], "Test Earthbender Treasure", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], earthbender, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    earthbender->setManaSpent(kSpent);
    rules::SpentProvenance spent;
    spent.known = true;
    spent.low[0] = spent.high[0] = 2; // Treasure
    earthbender->setSpentFrom(spent);
    ASSERT_EQ(moveCmd(players[0], earthbender, ZoneNames::STACK, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(gained(), 2);

    Server_Card *skyraider = place(players[0], "Test Skyraider Treasure", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], skyraider, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    skyraider->setManaSpent(kSpent);
    skyraider->setSpentFrom(spent);
    EXPECT_EQ(gained(), 2);
}

TEST_F(TriggeredManaSpentTest, ASpellsOwnCastTriggerReadsWhetherTheSpellWasKicked)
{
    startGame();
    Server_Card *skyraider = place(players[0], "Test Skyraider Kicked", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], skyraider, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    skyraider->setKickerPaid(1, false);
    EXPECT_EQ(gained(), 1);
}

TEST_F(TriggeredManaSpentTest, ADelayedCastTriggerWithNoSourcePermanentDoesNotReadTheCastSpellsKick)
{
    startGame();
    Server_Card *storm = place(players[0], "Test Storm", ZoneNames::HAND);
    ASSERT_NE(storm, nullptr);
    ASSERT_EQ(moveCmd(players[0], storm, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], storm, ZoneNames::STACK, ZoneNames::TABLE), Response::RespOk);
    {
        GameEventStorage etb;
        resolveOffer(etb); // the ETB trigger sets up the delayed SpellCast trigger
    }
    ASSERT_EQ(moveCmd(players[0], storm, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], storm, ZoneNames::GRAVE, ZoneNames::TABLE), Response::RespOk);
    for (Server_Card *offer : offers(players[0])) {
        ASSERT_EQ(moveCmd(players[0], offer, ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    }
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    bolt->setKickerPaid(1, false);
    EXPECT_TRUE(staysManual()) << "the delayed trigger has no source permanent, so the cast spell's kick is not its";
}

TEST_F(TriggeredManaSpentTest, AThresholdGateReadsKnownTotalsOnBothSides)
{
    startGame();
    place(players[0], "Test Opus", ZoneNames::TABLE);
    Server_Card *small = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], small, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    small->setManaSpent({0, 0, 0, 1, 0, 3}); // four mana
    EXPECT_EQ(gained(), 1);
    Server_Card *big = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], big, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    big->setManaSpent({0, 0, 0, 1, 0, 4}); // five mana
    EXPECT_EQ(gained(), 3);
}

/// The +1/+1 counter goes on first, so the mana equals the power with it; undo takes back both.
TEST_F(TriggeredManaSpentTest, ManaEqualToPowerCountsTheCounterPutFirst)
{
    startGame();
    Server_Card *maestro = place(players[0], "Test Maestro", ZoneNames::TABLE);
    const auto red = [this]() {
        for (const Server_Counter *counter : players[0]->getCounters()) {
            if (counter->getName() == QLatin1String("r")) {
                return counter->getCount();
            }
        }
        return -1;
    };
    Server_Card *small = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], small, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    small->setManaSpent({0, 0, 0, 1, 0, 3}); // four mana: the counter only
    GameEventStorage first;
    resolveOffer(first);
    const int plus = maestro->counterIdForType(QStringLiteral("+1/+1"));
    EXPECT_EQ(maestro->getCounter(plus), 1);
    EXPECT_EQ(red(), 0);
    Server_Card *big = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], big, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    big->setManaSpent({0, 0, 0, 1, 0, 4}); // five mana
    GameEventStorage second;
    resolveOffer(second);
    EXPECT_EQ(maestro->getCounter(plus), 2);
    EXPECT_EQ(red(), 4) << "a 2/2 with two counters, the second one put on by this trigger";
    Command_UndoResolve undo;
    GameEventStorage third;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, third), Response::RespOk);
    EXPECT_EQ(maestro->getCounter(plus), 1);
    EXPECT_EQ(red(), 0);
}

TEST_F(TriggeredManaSpentTest, AThresholdGateStaysManualWhenTheTotalIsUnknown)
{
    startGame();
    place(players[0], "Test Opus", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(staysManual()) << "an unknown total must not take the below-five branch";
}

/// Tellah, Great Sage's chain: at two mana the Hero token is made and the gated tail does nothing. The gated
/// Sacrifice must stay planned with its condition read once (not guarded), or the earlier Token step would make
/// the whole trigger refuse as depending on what the Token did first.
TEST_F(TriggeredManaSpentTest, TellahChainAtTwoManaMakesTheHeroTokenAndSkipsTheGatedTail)
{
    startGame();
    Server_Card *tellah = place(players[0], "Test Tellah", ZoneNames::TABLE);
    ASSERT_NE(tellah, nullptr);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    const int handBeforeCast = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    bolt->setManaSpent({0, 0, 0, 0, 0, 2});
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    resolveOffer(ges);

    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), handBeforeCast - 1)
        << "no draw below four mana";
    int heroes = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        heroes += card->getTokenScript() == QLatin1String("c_1_1_hero") ? 1 : 0;
    }
    EXPECT_EQ(heroes, 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(tellah));
    for (int i = 1; i < 3; ++i) {
        EXPECT_EQ(players[i]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), 40);
    }
}

/// At eight mana the same chain draws two, sacrifices Tellah and deals eight to each opponent.
TEST_F(TriggeredManaSpentTest, TellahChainAtEightManaDrawsSacrificesAndDealsEight)
{
    startGame();
    Server_Card *tellah = place(players[0], "Test Tellah", ZoneNames::TABLE);
    ASSERT_NE(tellah, nullptr);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    const int handBeforeCast = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    ASSERT_EQ(moveCmd(players[0], bolt, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    bolt->setManaSpent({0, 0, 0, 0, 0, 8});
    ASSERT_EQ(offers(players[0]).size(), 1);
    GameEventStorage ges;
    resolveOffer(ges);

    EXPECT_EQ(int(zone(players[0], ZoneNames::HAND)->getCards().size()), handBeforeCast - 1 + 2);
    int heroes = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        heroes += card->getTokenScript() == QLatin1String("c_1_1_hero") ? 1 : 0;
    }
    EXPECT_EQ(heroes, 1);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(tellah));
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().contains(tellah));
    for (int i = 1; i < 3; ++i) {
        EXPECT_EQ(players[i]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), 40 - 8);
    }
}

TEST(TriggeredManaSpentSupport, OnlyASpellCastTriggerSuppliesIt)
{
    const auto face = [](const char *trigger) {
        rules::CardFace result;
        result.triggers.append(rules::ScriptAbility::parse(trigger));
        result.svars.insert("TrigGain", "DB$ GainLife | Defined$ You | LifeAmount$ X");
        result.svars.insert("X", "TriggeredCard$CastTotalManaSpent");
        return result;
    };
    EXPECT_TRUE(rules::checkSupport(face("Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | "
                                         "TriggerZones$ Battlefield | Execute$ TrigGain"))
                    .abilities[0]
                    .supported);
    EXPECT_FALSE(
        rules::checkSupport(face("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                 "ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigGain"))
            .abilities[0]
            .supported);
}
