/** @file train_t8_601_zone_moves_with_shuffles_and_defined_players_test.cpp
 *  @brief t8-601: after a ChangeZoneAll shuffles exiled cards back, a Play of the imprinted cards may follow. Uses
 * made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Picks the lowest candidate, as the server's Fisher-Yates shuffle calls rand(start, i).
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

// Wand of Wonder's shape: roll a d20 (the result is X), each opponent exiles until an instant or sorcery, the rest is
// shuffled back, and up to X of the imprinted cards are cast free.
const char *kWandScript =
    "Name:Test Wand\nManaCost:1 R\nTypes:Artifact\n"
    "A:AB$ RollDice | Cost$ 0 | Sides$ 20 | ResultSVar$ X | SubAbility$ DBDig\n"
    "SVar:DBDig:DB$ DigUntil | Defined$ Player.Opponent | Valid$ Instant,Sorcery | FoundDestination$ Exile "
    "| RevealedDestination$ Exile | ImprintFound$ True | RememberRevealed$ True | SubAbility$ DBShuffle\n"
    "SVar:DBShuffle:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered+!IsImprinted | Origin$ Exile "
    "| Destination$ Library | Shuffle$ True | ForgetChanged$ True | SubAbility$ DBPlay\n"
    "SVar:DBPlay:DB$ Play | Defined$ Imprinted | WithoutManaCost$ True | ValidSA$ Instant,Sorcery | Optional$ True "
    "| Amount$ X | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"wand", kWandScript},
    {"hero", "Name:Test Hero\nManaCost:2\nTypes:Creature Human Hero\nPT:2/2\n"},
    {"rally",
     "Name:Test Rally\nManaCost:W\nTypes:Instant\n"
     "A:SP$ Effect | RememberObjects$ Targeted | ReplacementEffects$ ETBCreat | ExileOnMoved$ Graveyard | "
     "SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZone | ValidTgts$ Creature.YouOwn | Origin$ Graveyard | Destination$ Battlefield\n"
     "SVar:ETBCreat:Event$ Moved | ValidCard$ Hero.IsRemembered | Destination$ Battlefield | ReplaceWith$ DBPutP1P1 | "
     "ReplacementResult$ Updated | Description$ Test.\n"
     "SVar:DBPutP1P1:DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ 1\n"},
};

class T8601ZoneMovesTest : public ::testing::Test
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

    static std::string makeDeck()
    {
        DeckList deck;
        for (int i = 0; i < 4; ++i) {
            deck.addCard("Test Wand", "main");
        }
        for (int i = 0; i < 6; ++i) {
            deck.addCard("Test Bolt", "main");
        }
        deck.addCard("Test Hero", "main");
        deck.addCard("Test Rally", "main");
        for (int i = 0; i < 28; ++i) {
            deck.addCard("Test Bear", "main");
        }
        return deck.writeToString_Native().toStdString();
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

    /// Activates the wand's ability and returns the ability token on the stack.
    Server_Card *activateWand(Server_Card *wand)
    {
        Command_ActivateAbility activate;
        activate.set_card_id(wand->getId());
        activate.set_ability_index(0);
        activate.set_pay_cost(false);
        ResponseContainer rc(0);
        GameEventStorage ges;
        if (players[0]->cmdActivateAbility(activate, rc, ges) != Response::RespOk) {
            return nullptr;
        }
        return zone(players[0], ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static QList<int> ids(Server_Player *player, const char *zoneName)
    {
        QList<int> out;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            out.append(card->getId());
        }
        return out;
    }

    static QSet<int> idSet(Server_Player *player, const char *zoneName)
    {
        QSet<int> out;
        for (int id : ids(player, zoneName)) {
            out.insert(id);
        }
        return out;
    }

    static QString refusal(const GameEventStorage &ges)
    {
        QString partial;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
                if (notice.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                    partial = QString::fromStdString(notice.reason());
                }
            }
        }
        return partial;
    }

    static bool shuffled(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_Shuffle::ext)) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

// The support side: a Play of the imprinted cards may follow a shuffling ChangeZoneAll; a Play that reads the top of
// a library stays refused.
TEST_F(T8601ZoneMovesTest, PlayOfImprintedAfterShuffleIsSupported)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kWandScript)).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
}

TEST_F(T8601ZoneMovesTest, PlayOfTopOfLibraryAfterShuffleStaysManual)
{
    QString text = QString::fromLatin1(kWandScript);
    text.replace(QStringLiteral("Defined$ Imprinted"), QStringLiteral("Defined$ TopOfLibrary"));
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}

// A head Effect that remembers `Targeted` names the target a later link of the chain chose (Winter Soldier's shape).
static const char *const kHeadEffectScript =
    "Name:Test Soldier\n"
    "ManaCost:4 W\n"
    "Types:Creature Human Hero\n"
    "PT:3/5\n"
    "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigEffect | "
    "TriggerDescription$ Test.\n"
    "SVar:TrigEffect:DB$ Effect | RememberObjects$ Targeted | ReplacementEffects$ ETBCreat | ExileOnMoved$ Graveyard | "
    "SubAbility$ DBReturn\n"
    "SVar:DBReturn:DB$ ChangeZone | ValidTgts$ Creature.YouOwn+cmcLEX | Origin$ Graveyard | Destination$ Battlefield\n"
    "SVar:ETBCreat:Event$ Moved | ValidCard$ Hero.IsRemembered | Destination$ Battlefield | ReplaceWith$ DBPutP1P1 | "
    "ReplacementResult$ Updated | Description$ Test.\n"
    "SVar:DBPutP1P1:DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | ETB$ True | CounterNum$ 1\n"
    "SVar:X:Count$CardPower\n"
    "Oracle:Test.\n";

TEST_F(T8601ZoneMovesTest, HeadEffectRememberingTargetedNamesALaterLinksTarget)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kHeadEffectScript)).faces[0]);
    for (const auto &ability : s.abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(QLatin1Char(',')).toStdString();
    }
}

TEST_F(T8601ZoneMovesTest, HeadEffectRememberingTargetedWithNoTargetingLinkStaysManual)
{
    QString text = QString::fromLatin1(kHeadEffectScript);
    text.replace(QStringLiteral("ValidTgts$ Creature.YouOwn+cmcLEX | "), QString());
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    bool anyUnsupported = false;
    for (const auto &ability : s.abilities) {
        anyUnsupported = anyUnsupported || !ability.supported;
    }
    EXPECT_TRUE(anyUnsupported);
}

// Resolving a head Effect that remembers the returned Hero: the return puts it on the battlefield with the +1/+1
// counter the effect's enter replacement gives it, though the Hero was in the graveyard when remembered.
TEST_F(T8601ZoneMovesTest, ReturnedRememberedHeroEntersWithTheEffectsCounter)
{
    startGame();
    Server_Card *hero = put(players[0], "Test Hero", ZoneNames::GRAVE);
    ASSERT_NE(hero, nullptr);
    Server_Card *spell = put(players[0], "Test Rally", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::GRAVE);
    arrow.set_target_card_id(hero->getId());
    ResponseContainer arrowRc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, arrowRc, arrowGes), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    ASSERT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(hero));
    const int id = hero->counterIdForType(QStringLiteral("P1P1"));
    EXPECT_TRUE(id >= 0 && hero->getCounter(id) == 1) << "the returned Hero gets its +1/+1 counter";
}

// Resolving: the opponents' unfound cards are shuffled back into their libraries, so only the found instants stay
// in exile, and the free cast of the imprinted card is offered. Undo is refused by the existing revealed-card rule (the
// dig reveals the opponents' cards).
TEST_F(T8601ZoneMovesTest, ResolveShufflesBackAndDecliningTheCastLeavesTheFoundSpells)
{
    startGame();
    Server_Card *wand = put(players[0], "Test Wand");
    ASSERT_NE(wand, nullptr);
    const QSet<int> libBefore1 = idSet(players[1], ZoneNames::DECK);
    const QSet<int> libBefore2 = idSet(players[2], ZoneNames::DECK);
    Server_Card *spell = activateWand(wand);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage declined;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {}, declined), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(wand->getImprintedCards().isEmpty()) << "Cleanup ClearImprinted$ forgets the source's imprints";
    for (int i = 1; i < 3; ++i) {
        const QSet<int> exiled = idSet(players[i], ZoneNames::EXILE);
        EXPECT_EQ(exiled.size(), 1) << "only the found instant stays in exile";
        for (int id : exiled) {
            EXPECT_EQ(zone(players[i], ZoneNames::EXILE)->getCard(id)->getName(), QStringLiteral("Test Bolt"));
        }
        EXPECT_EQ(idSet(players[i], ZoneNames::DECK).size() + exiled.size(), (i == 1 ? libBefore1 : libBefore2).size());
    }
}

// Accepting the offer puts one of the imprinted instants on the stack for free.
TEST_F(T8601ZoneMovesTest, AcceptingTheOfferCastsAnImprintedInstant)
{
    startGame();
    Server_Card *wand = put(players[0], "Test Wand");
    ASSERT_NE(wand, nullptr);
    Server_Card *spell = activateWand(wand);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    for (int step = 0; step < 4 && game->getPendingResolve(); ++step) {
        GameEventStorage answered;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, answered), Response::RespOk);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    bool boltOnStack = false;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        boltOnStack = boltOnStack || card->getName() == QStringLiteral("Test Bolt");
    }
    EXPECT_TRUE(boltOnStack);
}

// The pick prompt never offers a larger limit than there are cards, and a pick that allows none is not followed by a
// second "Cast it?" confirm, whatever the roll was.
TEST_F(T8601ZoneMovesTest, PickPromptLimitIsCappedAndIsNotFollowedByAConfirm)
{
    startGame();
    Server_Card *wand = put(players[0], "Test Wand");
    ASSERT_NE(wand, nullptr);
    Server_Card *spell = activateWand(wand);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec first = game->getPendingResolve()->spec;
    if (first.kind == PromptSpec::PickCards) {
        EXPECT_LE(first.max, int(first.options.size()));
        EXPECT_EQ(first.min, 0);
    }
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, answered), Response::RespOk);
    if (first.kind == PromptSpec::PickCards) {
        EXPECT_EQ(game->getPendingResolve(), nullptr) << "no extra confirm after a pick that allowed none";
    }
}
