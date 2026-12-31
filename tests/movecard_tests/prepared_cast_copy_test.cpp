/** @file prepared_cast_copy_test.cpp
 *  @brief PREPARED-3 (CR 723.3c, 601.2i): Command_ActivateAbility with `cast_prepared` casts a copy of the prepare
 * spell of a prepared permanent. The permanent stops being prepared as the spell is cast, the copy has only the prepare
 *         spell's characteristics (never a copy exception of the permanent), it counts as a cast (history, SpellCast
 *         triggers, "can't cast"), `pay_cost` pays it as a spell cast from exile, and one undo takes it all back.
 *         Three players. Made-up cards.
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

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"fox", "Name:Test Fox\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nAlternateMode:Prepare\nALTERNATE\n\n"
            "Name:Test Hop\nManaCost:G\nTypes:Instant\nA:SP$ GainLife | Cost$ G | LifeAmount$ 3\n"},
    {"mule", "Name:Test Mule\nManaCost:2 W\nTypes:Creature Mule\nPT:2/3\nAlternateMode:Prepare\nALTERNATE\n\n"
             "Name:Test Slow\nManaCost:1 G\nTypes:Sorcery\nA:SP$ GainLife | Cost$ 1 G | LifeAmount$ 2\n"},
    {"xer", "Name:Test Xer\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nAlternateMode:Prepare\nALTERNATE\n\n"
            "Name:Test Xspell\nManaCost:X G\nTypes:Instant\nA:SP$ GainLife | Cost$ X G | LifeAmount$ X\n"
            "SVar:X:Count$xPaid\n"},
    {"plain", "Name:Test Plain\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"frog", "Name:Test Frog\nManaCost:1 G\nTypes:Creature Frog\nPT:1/1\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
                "Execute$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"lock",
     "Name:Test Lock\nManaCost:2\nTypes:Artifact\n"
     "S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player | NumLimitEachTurn$ 1 | Description$ One spell each "
     "turn.\n"},
    {"cache", "Name:Test Cache\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature\n"},
    {"exiler", "Name:Test Exiler\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.wasCastFromExile\n"},
    {"bolt", "Name:Test Bolt\nManaCost:G\nTypes:Instant\nA:SP$ GainLife | Cost$ G | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Fox", "Test Mule", "Test Xer", "Test Plain", "Test Frog", "Test Watcher",
                                 "Test Lock", "Test Cache", "Test Exiler", "Test Bolt"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class PreparedCastCopyTest : public ::testing::Test
{
public:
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    /// A prepared permanent of @p name on @p player's battlefield.
    static Server_Card *preparedPermanent(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name);
        if (card) {
            card->setPrepared(true);
        }
        return card;
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        resolveFromUnder(player, command, ges);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode castPrepared(Server_Player *player,
                                               const Server_Card *card,
                                               GameEventStorage &ges,
                                               bool payCost = false,
                                               int x = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card ? card->getId() : 4321);
        cmd->set_zone("table");
        cmd->set_cast_prepared(true);
        cmd->set_pay_cost(payCost);
        if (x >= 0) {
            cmd->set_x(x);
        }
        return send(player, command, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command, ges);
    }

    static bool reportedPrepared(Server_Card *card)
    {
        ServerInfo_Card info;
        card->getInfo(&info);
        return info.prepared();
    }

    /// The copy of the prepare spell on @p player's stack (the one that is not an offered trigger), or null.
    static Server_Card *copyOnStack(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (!card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    static int stackSize(Server_Player *player)
    {
        return int(zone(player, ZoneNames::STACK)->getCards().size());
    }

    static int gId(Server_Player *player)
    {
        return ManaTapper::counterIdFor(player, QLatin1Char('G'));
    }
    static int green(Server_Player *player)
    {
        return player->getCounters().value(gId(player))->getCount();
    }
    static void setGreen(Server_Player *player, int value)
    {
        Command_SetCounter cmd;
        cmd.set_counter_id(gId(player));
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdSetCounter(cmd, rc, ges), Response::RespOk);
    }
    static Response::ResponseCode tapFor(Server_Player *player, const Server_Card *card)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        cmd.add_choice("G");
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, rc, ges);
    }
    static int lotted(Server_Player *player)
    {
        return player->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('G')));
    }
};

} // namespace

TEST_F(PreparedCastCopyTest, AnInstantPrepareSpellIsCastAnytimeAndTheCopyIsOnTheStack)
{
    startGame();
    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    ASSERT_NE(fox, nullptr);
    ASSERT_TRUE(reportedPrepared(fox));
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(players[0], fox, ges), Response::RespOk);
    Server_Card *copy = copyOnStack(players[0]);
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->getName(), QStringLiteral("Test Hop")) << "the copy is the prepare spell, not the creature";
    EXPECT_EQ(copy->getCastFromZone(), QString::fromLatin1(ZoneNames::EXILE));
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CAST_RESTRICTED).isEmpty()) << "an instant needs no timing advice";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(fox->getId()), fox) << "the permanent stays";
}

TEST_F(PreparedCastCopyTest, ASorceryPrepareSpellOutsideSorcerySpeedGetsTheTimingAdvice)
{
    startGame();
    Server_Card *mule = preparedPermanent(players[0], QStringLiteral("Test Mule"));
    ASSERT_NE(mule, nullptr);
    // Someone else's turn, so a sorcery is out of timing.
    game->setActivePlayer(1);
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(players[0], mule, ges), Response::RespOk) << "advisory only";
    EXPECT_FALSE(noticesOf(ges, Event_GameLogNotice::CAST_RESTRICTED).isEmpty());
    ASSERT_NE(copyOnStack(players[0]), nullptr);
}

TEST_F(PreparedCastCopyTest, CastingUnpreparesAndASecondCastIsRefused)
{
    startGame();
    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(players[0], fox, ges), Response::RespOk);
    EXPECT_FALSE(fox->isPrepared());
    EXPECT_FALSE(reportedPrepared(fox)) << "clients are told by ServerInfo_Card.prepared";
    GameEventStorage again;
    EXPECT_NE(castPrepared(players[0], fox, again), Response::RespOk);
    EXPECT_EQ(stackSize(players[0]), 1) << "no second copy";
}

TEST_F(PreparedCastCopyTest, ARefusedCastChangesNothing)
{
    startGame();
    Server_Card *plain = put(players[0], QStringLiteral("Test Plain"));
    plain->setPrepared(true); // not possible in play: no prepare spell
    GameEventStorage ges;
    EXPECT_NE(castPrepared(players[0], plain, ges), Response::RespOk);
    EXPECT_TRUE(plain->isPrepared());
    EXPECT_EQ(stackSize(players[0]), 0);
    Server_Card *fox = put(players[0], QStringLiteral("Test Fox")); // never prepared
    GameEventStorage second;
    EXPECT_NE(castPrepared(players[0], fox, second), Response::RespOk);
    EXPECT_EQ(stackSize(players[0]), 0);
    EXPECT_NE(castPrepared(players[0], nullptr, second), Response::RespOk);
}

TEST_F(PreparedCastCopyTest, ACopyPermanentWithExceptionsCastsTheUnmodifiedPrepareSpell)
{
    startGame();
    // A "Test Frog"-named permanent that is a copy of Test Fox with "except it's a 1/1 green Frog" exceptions.
    Server_Card *copyPermanent = put(players[0], QStringLiteral("Test Frog"));
    copyPermanent->setCopyOf(QStringLiteral("Test Fox"));
    CardRulesState::CopyMods mods;
    mods.setsPower = mods.setsToughness = true;
    mods.power = mods.toughness = 1;
    mods.setsColor = true;
    mods.colors = {QStringLiteral("G")};
    mods.addTypes = {QStringLiteral("Frog")};
    copyPermanent->setCopyMods(mods);
    copyPermanent->setPrepared(true);
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(players[0], copyPermanent, ges), Response::RespOk);
    Server_Card *copy = copyOnStack(players[0]);
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->getName(), QStringLiteral("Test Hop")) << "the prepare spell of what it copies";
    EXPECT_TRUE(copy->getCopyMods().isEmpty()) << "the permanent's copy exceptions do not reach the spell";
    EXPECT_FALSE(copyPermanent->isPrepared());
}

TEST_F(PreparedCastCopyTest, TheSpellCastTriggerFiresAndResolvingRunsTheEffect)
{
    startGame();
    put(players[0], QStringLiteral("Test Watcher"));
    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(players[0], fox, ges), Response::RespOk);
    int offered = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        offered += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offered, 1) << "whenever you cast a spell offered one trigger";
    Server_Card *copy = copyOnStack(players[0]);
    ASSERT_NE(copy, nullptr);
    GameEventStorage resolved;
    ASSERT_EQ(resolve(players[0], copy, resolved), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 3) << "the prepare spell's effect ran";
    EXPECT_EQ(copyOnStack(players[0]), nullptr) << "a copy of a spell ceases to exist";
}

TEST_F(PreparedCastCopyTest, PayCostPaysTheSpellsCostAndXAndKeepsTheCopyOffTheBattlefield)
{
    startGame();
    Server_Card *xer = preparedPermanent(players[0], QStringLiteral("Test Xer"));
    setGreen(players[0], 5);
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(players[0], xer, ges, true, 2), Response::RespOk);
    EXPECT_EQ(green(players[0]), 2) << "{X}{G} with X = 2 paid 3 of 5";
    EXPECT_FALSE(xer->isPrepared());
    ASSERT_NE(copyOnStack(players[0]), nullptr);

    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    setGreen(players[0], 4);
    GameEventStorage second;
    ASSERT_EQ(castPrepared(players[0], fox, second, true), Response::RespOk);
    EXPECT_EQ(green(players[0]), 3) << "{G} paid";
}

TEST_F(PreparedCastCopyTest, ACostThatCannotBePaidChangesNothing)
{
    startGame();
    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    setGreen(players[0], 0);
    GameEventStorage ges;
    EXPECT_NE(castPrepared(players[0], fox, ges, true), Response::RespOk);
    EXPECT_TRUE(fox->isPrepared());
    EXPECT_EQ(stackSize(players[0]), 0);
    EXPECT_EQ(green(players[0]), 0);
}

TEST_F(PreparedCastCopyTest, RestrictedManaForExileCastsPaysAndOtherRestrictedManaIsRefused)
{
    startGame();
    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    // Mana that only pays for creature spells can't pay for the prepare spell: nothing is cast.
    ASSERT_EQ(tapFor(players[0], put(players[0], QStringLiteral("Test Cache"))), Response::RespOk);
    ASSERT_EQ(lotted(players[0]), 1);
    GameEventStorage refused;
    EXPECT_NE(castPrepared(players[0], fox, refused, true), Response::RespOk);
    EXPECT_TRUE(fox->isPrepared()) << "still prepared";
    EXPECT_EQ(stackSize(players[0]), 0) << "no stack copy";
    EXPECT_EQ(green(players[0]), 1);
    EXPECT_EQ(lotted(players[0]), 1);

    // Mana for spells cast from exile pays for it (CR 723.3c).
    ASSERT_EQ(tapFor(players[0], put(players[0], QStringLiteral("Test Exiler"))), Response::RespOk);
    GameEventStorage paid;
    EXPECT_EQ(castPrepared(players[0], fox, paid, true), Response::RespOk);
    EXPECT_FALSE(fox->isPrepared());
    EXPECT_EQ(green(players[0]), 1) << "one of the two G was spent";
}

TEST_F(PreparedCastCopyTest, OnlyTheCurrentControllerCanCastAndNobodyOnceItLeaves)
{
    startGame();
    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    // Control passes to player 1 (CR 723.3a: the designation stays with the permanent).
    {
        const Server_AbstractPlayer::CrossOwnerMoves cross(players[0]);
        CardToMove move;
        move.set_card_id(fox->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[1], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }
    Server_Card *moved = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        moved = card->getName() == QStringLiteral("Test Fox") ? card : moved;
    }
    ASSERT_NE(moved, nullptr);
    ASSERT_TRUE(moved->isPrepared());
    GameEventStorage old;
    EXPECT_NE(castPrepared(players[0], fox, old), Response::RespOk) << "the old controller may not";
    EXPECT_EQ(stackSize(players[0]), 0);
    GameEventStorage now;
    EXPECT_EQ(castPrepared(players[1], moved, now), Response::RespOk) << "the new controller may";
    EXPECT_EQ(stackSize(players[1]), 1);

    // Once it left the battlefield nobody can.
    Server_Card *second = preparedPermanent(players[2], QStringLiteral("Test Mule"));
    const int id = second->getId();
    CardToMove away;
    away.set_card_id(id);
    GameEventStorage left;
    ASSERT_EQ(players[2]->moveCard(left, zone(players[2], ZoneNames::TABLE), {&away},
                                   zone(players[2], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage late;
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(id);
    cmd->set_zone("table");
    cmd->set_cast_prepared(true);
    EXPECT_NE(send(players[2], command, late), Response::RespOk);
    EXPECT_EQ(stackSize(players[2]), 0);
}

TEST_F(PreparedCastCopyTest, TheCastCountsAndACantCastStaticRefusesItWithNothingChanged)
{
    startGame();
    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(players[0], fox, ges), Response::RespOk);
    ASSERT_NE(game->getTurnHistory(), nullptr);
    int casts = 0;
    for (const auto &cast : game->getTurnHistory()->casts) {
        casts += cast.casterId == players[0]->getPlayerId() ? 1 : 0;
    }
    EXPECT_EQ(casts, 1) << "the cast is in the turn's cast history";

    // "Each player can't cast more than one spell each turn": the second cast is refused.
    put(players[0], QStringLiteral("Test Lock"));
    Server_Card *mule = preparedPermanent(players[0], QStringLiteral("Test Mule"));
    const int stackBefore = stackSize(players[0]);
    GameEventStorage refused;
    EXPECT_NE(castPrepared(players[0], mule, refused), Response::RespOk);
    EXPECT_TRUE(mule->isPrepared());
    EXPECT_EQ(stackSize(players[0]), stackBefore);
    EXPECT_FALSE(noticesOf(refused, Event_GameLogNotice::CAST_RESTRICTED).isEmpty());
}

TEST_F(PreparedCastCopyTest, OneUndoTakesBackThePreparedDesignationTheCopyAndThePayment)
{
    startGame();
    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    setGreen(players[0], 3);
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(players[0], fox, ges, true), Response::RespOk);
    ASSERT_EQ(green(players[0]), 2);
    ASSERT_FALSE(fox->isPrepared());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(fox->isPrepared());
    EXPECT_TRUE(reportedPrepared(fox));
    EXPECT_EQ(stackSize(players[0]), 0);
    EXPECT_EQ(green(players[0]), 3) << "the payment came back";
    int casts = 0;
    for (const auto &cast : game->getTurnHistory()->casts) {
        casts += cast.casterId == players[0]->getPlayerId() ? 1 : 0;
    }
    EXPECT_EQ(casts, 0) << "the cast left the history";
    GameEventStorage again;
    EXPECT_EQ(castPrepared(players[0], fox, again), Response::RespOk) << "it can be cast again";
}

TEST_F(PreparedCastCopyTest, UndoIsRefusedOnceTheCopyLeftTheStack)
{
    startGame();
    Server_Card *fox = preparedPermanent(players[0], QStringLiteral("Test Fox"));
    GameEventStorage ges;
    ASSERT_EQ(castPrepared(players[0], fox, ges), Response::RespOk);
    Server_Card *copy = copyOnStack(players[0]);
    ASSERT_NE(copy, nullptr);
    CardToMove away;
    away.set_card_id(copy->getId());
    GameEventStorage moved;
    ASSERT_EQ(players[0]->moveCard(moved, zone(players[0], ZoneNames::STACK), {&away},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage undo;
    EXPECT_NE(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(fox->isPrepared()) << "nothing was put back";
}
