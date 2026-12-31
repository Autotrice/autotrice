/** @file train_t5a_remember_zone_move_producers_b_test.cpp
 *  @brief t5a-remember-zone-move-producers-b: link-memory producers on the draw, counter, destroy and dig APIs
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"bystander", "Name:Test Bystander\nManaCost:1 U\nTypes:Instant\n"},
    // RememberCountered: the countered spell is remembered by the link after it.
    {"counterspell",
     "Name:Test Counterspell\nManaCost:U U\nTypes:Instant\n"
     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCountered$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // RememberCounteredSA: the same memory for every countered stack object.
    {"counterall",
     "Name:Test Counter All\nManaCost:U U U\nTypes:Instant\n"
     "A:SP$ Counter | Defined$ ValidStack Spell.OppCtrl | RememberCounteredSA$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$RememberedSize\n"},
    // Swift Silence's shape: counter every other spell and draw one card per spell countered this way. With none on
    // the stack the remembered set is known-empty and the draw amount is 0.
    {"swiftsilence", "Name:Test Swift Silence\nManaCost:2 W U U\nTypes:Instant\n"
                     "A:SP$ Counter | Defined$ ValidStack Spell.Other | RememberCountered$ True | SubAbility$ DBDraw\n"
                     "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Remembered$Amount\n"},
    // RememberLKI: the destroyed creature is remembered for the later link.
    {"destroyer", "Name:Test Destroyer\nManaCost:1 B\nTypes:Instant\n"
                  "A:SP$ Destroy | ValidTgts$ Creature | RememberLKI$ True | SubAbility$ DBGain\n"
                  "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // ForgetOtherTargets beside RememberTargets: earlier remembered cards are dropped.
    {"forgetter",
     "Name:Test Forgetter\nManaCost:1 B\nTypes:Instant\n"
     "A:SP$ Destroy | ValidTgts$ Creature | RememberTargets$ True | ForgetOtherTargets$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // RememberAllObjects: the sweep's destroyed creatures are remembered.
    {"sweeper", "Name:Test Sweeper\nManaCost:2 B\nTypes:Sorcery\n"
                "A:SP$ DestroyAll | ValidCards$ Creature | RememberAllObjects$ True | SubAbility$ DBGain\n"
                "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // RememberRevealed: the cards the Dig reveals are remembered.
    {"peeker",
     "Name:Test Peeker\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ Dig | DigNum$ 3 | Reveal$ True | ChangeNum$ All | DestinationZone$ Exile | RememberRevealed$ True | "
     "SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // RememberMovedToZone: the cards put in the second destination are remembered.
    {"taster", "Name:Test Taster\nManaCost:2 B\nTypes:Sorcery\n"
               "A:SP$ Dig | DigNum$ 3 | ChangeNum$ 0 | DestinationZone2$ Graveyard | RememberMovedToZone$ 2 | "
               "SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // Imprint from a spell: the picked card stays in the resolve's memory.
    {"imprinter",
     "Name:Test Imprinter\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | Imprint$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Imprinted$Amount\n"},
    // ImprintRevealed from a spell (PeekAndReveal).
    {"peekimprint", "Name:Test Peek Imprint\nManaCost:U\nTypes:Sorcery\n"
                    "A:SP$ PeekAndReveal | PeekAmount$ 1 | NoPeek$ True | ImprintRevealed$ True | SubAbility$ DBGain\n"
                    "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Imprinted$Amount\n"},
    // ImprintRevealed from a spell (RevealHand): every revealed hand card is imprinted.
    {"handimprint", "Name:Test Hand Imprint\nManaCost:B\nTypes:Sorcery\n"
                    "A:SP$ RevealHand | Defined$ Opponent | ImprintRevealed$ True | SubAbility$ DBGain\n"
                    "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Imprinted$Amount\n"},
    // ImprintFound from a spell (DigUntil).
    {"untilimprint",
     "Name:Test Until Imprint\nManaCost:G\nTypes:Sorcery\n"
     "A:SP$ DigUntil | Defined$ You | Valid$ Card | FoundDestination$ Exile | RevealedDestination$ Exile | "
     "ImprintFound$ True | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Imprinted$Amount\n"},
    // ImprintSacrificed: the sacrificed permanents are imprinted for the later link.
    {"sacrificer", "Name:Test Sacrificer\nManaCost:2 B\nTypes:Sorcery\n"
                   "A:SP$ SacrificeAll | ValidCards$ Creature.YouCtrl | ImprintSacrificed$ True | SubAbility$ DBGain\n"
                   "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Imprinted$Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test Bystander", "Test Counterspell", "Test Counter All", "Test Swift Silence", "Test Destroyer",
          "Test Forgetter", "Test Sweeper", "Test Peeker", "Test Taster", "Test Imprinter", "Test Peek Imprint",
          "Test Hand Imprint", "Test Until Imprint", "Test Sacrificer"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT5aRememberZoneMoveProducersBTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(0)->getCount();
    }
};

TEST_F(TrainT5aRememberZoneMoveProducersBTest, CounterRememberedCardFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    Server_Card *victim = put(opponent, "Test Bystander", ZoneNames::STACK);
    ASSERT_NE(victim, nullptr);
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Counterspell", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(caster, spell, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 1);
    EXPECT_TRUE(zone(opponent, ZoneNames::STACK)->getCards().isEmpty());
    // One undo puts the countered spell back and takes the life again.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life);
    EXPECT_EQ(zone(opponent, ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, CounterCounteredSARemembersEveryObject)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    ASSERT_NE(put(opponent, "Test Bystander", ZoneNames::STACK), nullptr);
    ASSERT_NE(put(opponent, "Test Bystander", ZoneNames::STACK), nullptr);
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Counter All", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 2);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, SwiftSilenceWithNoOtherSpellDrawsZeroAndWithSpellsDrawsEach)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    Server_Card *spell = put(caster, "Test Swift Silence", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int handBefore = zone(caster, ZoneNames::HAND)->getCards().size();
    GameEventStorage empty;
    ASSERT_EQ(resolve(caster, spell, empty), Response::RespOk);
    EXPECT_EQ(zone(caster, ZoneNames::HAND)->getCards().size(), handBefore) << "no spell countered: draw 0";

    GameEventStorage undoEmpty;
    ASSERT_EQ(undoResolve(caster, undoEmpty), Response::RespOk);
    EXPECT_EQ(zone(caster, ZoneNames::STACK)->getCards().size(), 1);

    ASSERT_NE(put(opponent, "Test Bystander", ZoneNames::STACK), nullptr);
    ASSERT_NE(put(opponent, "Test Bystander", ZoneNames::STACK), nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(opponent, ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(zone(caster, ZoneNames::HAND)->getCards().size(), handBefore + 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(zone(opponent, ZoneNames::STACK)->getCards().size(), 2);
    EXPECT_EQ(zone(caster, ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, DestroyRememberLkiFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *owner = players[1];
    Server_Card *bear = put(owner, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Destroyer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(caster, spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 1);
    EXPECT_EQ(zone(owner, ZoneNames::TABLE)->getCards().size(), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life);
    EXPECT_EQ(zone(owner, ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, DestroyForgetOtherTargetsKeepsOnlyThisTarget)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *owner = players[1];
    Server_Card *bear = put(owner, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Forgetter", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(caster, spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 1);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, DestroyAllRememberAllObjectsFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *owner = players[1];
    ASSERT_NE(put(owner, "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(owner, "Test Bear", ZoneNames::TABLE), nullptr);
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Sweeper", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 2);
    EXPECT_EQ(zone(owner, ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, DigRememberRevealedFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Peeker", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 3);
    EXPECT_EQ(zone(caster, ZoneNames::EXILE)->getCards().size(), 3);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, DigRememberMovedToZoneFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Taster", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 3);
    // The three cards put into the graveyard by the Dig (the resolved spell joins them).
    int dug = 0;
    for (const Server_Card *c : zone(caster, ZoneNames::GRAVE)->getCards()) {
        dug += c->getName() != QLatin1String("Test Taster") ? 1 : 0;
    }
    EXPECT_EQ(dug, 3);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, DigImprintFromASpellFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Imprinter", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 1);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, PeekAndRevealImprintFromASpellFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Peek Imprint", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 1);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, RevealHandImprintFromASpellFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    // Opening hands aren't dealt by the server, so give the opponent two cards to reveal.
    ASSERT_NE(put(opponent, "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(opponent, "Test Bear", ZoneNames::HAND), nullptr);
    const int hand = zone(opponent, ZoneNames::HAND)->getCards().size();
    ASSERT_GT(hand, 0);
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Hand Imprint", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + hand);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, DigUntilImprintFoundFromASpellFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Until Imprint", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 1);
    EXPECT_EQ(zone(caster, ZoneNames::EXILE)->getCards().size(), 1);
}

TEST_F(TrainT5aRememberZoneMoveProducersBTest, SacrificeAllImprintFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    ASSERT_NE(put(caster, "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(caster, "Test Bear", ZoneNames::TABLE), nullptr);
    const int life = lifeOf(caster);
    Server_Card *spell = put(caster, "Test Sacrificer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(caster), life + 2);
    EXPECT_EQ(zone(caster, ZoneNames::TABLE)->getCards().size(), 0);
}

} // namespace
