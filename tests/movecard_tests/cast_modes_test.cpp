/** @file cast_modes_test.cpp
 *  @brief MODES-AT-CAST: a Charm spell's modes are chosen when it is cast and stored on the stack card. Real Forge scripts need FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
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
    {"twin", "Name:Test Twin\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Charm | Choices$ DBDraw,DBGain | CharmNum$ 2\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 4 | SpellDescription$ Gain 4 life.\n"},
    {"deadend", "Name:Test Dead End\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ Charm | Choices$ DBKill,DBSmite\n"
                "SVar:DBKill:DB$ Destroy | ValidTgts$ Creature | SpellDescription$ Destroy target creature.\n"
                "SVar:DBSmite:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | SpellDescription$ Two damage to target creature.\n"},
    {"upto", "Name:Test Upto\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Charm | MinCharmNum$ 0 | CharmNum$ X | Choices$ DBDraw,DBGain\n"
             "SVar:X:Count$Valid Creature.YouCtrl\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 4 | SpellDescription$ Gain 4 life.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Twin", "Archdruid's Charm", "Family Reunion"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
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

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class ModesAtCastTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool automate = true;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const char *file : {"f/family_reunion.txt", "a/archdruids_charm.txt"}) {
            QFile f(QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER") + "/" + file);
            if (f.open(QIODevice::ReadOnly)) {
                server.library.addScript(file, QString::fromUtf8(f.readAll()));
            }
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
        return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
    }

    /// Activates ability @p index of @p card; the ability token is the new top of the caster's stack.
    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    static Response::ResponseCode answerAmounts(Server_Player *player,
                                                unsigned promptId,
                                                std::initializer_list<int> amounts,
                                                GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int amount : amounts) {
            cmd.add_amount(amount);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};




} // namespace

#define NEED_FORGE()                                                                                                   \
    if (QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER").isEmpty()) {                                                                   \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

namespace
{
/// Puts the first card called @p name into hand if it is not there, then casts it (hand to stack) by a move, and runs
/// the cast-time questions as the command processor does after a move.
Server_Card *castFromHand(Server_Game *game, Server_Player *player, const QString &name, GameEventStorage &ges)
{
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
    auto find = [&]() -> Server_Card * {
        for (Server_Card *card : hand->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    };
    if (!find()) {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove draw;
                draw.set_card_id(i);
                GameEventStorage quiet;
                EXPECT_EQ(player->moveCard(quiet, deck, {&draw}, hand, 0, 0), Response::RespOk);
                break;
            }
        }
    }
    Server_Card *card = find();
    EXPECT_NE(card, nullptr);
    if (!card) {
        return nullptr;
    }
    CardToMove move;
    move.set_card_id(card->getId());
    EXPECT_EQ(player->moveCard(ges, hand, {&move}, stack, 0, 0), Response::RespOk);
    game->openCastChoices(ges);
    return stack->getCards().last();
}
} // namespace

TEST_F(ModesAtCastTest, ArchdruidModeIsStoredAtCastShownAndUsedAtResolve)
{
    NEED_FORGE();
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    Server_Card *foe = put(players[1], "Test Bear", ZoneNames::TABLE);
    foe->setPT("5/5");

    GameEventStorage ges;
    Server_Card *spell = castFromHand(game, players[0], "Archdruid's Charm", ges);
    ASSERT_NE(spell, nullptr);
    // The caster is asked right away, with only the modes that have a legal target (no artifact or enchantment).
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    EXPECT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(ask.prompt().source_card_id(), spell->getId());
    EXPECT_GT(requestOf(ges, true).prompt().prompt_id(), 0u); // the other players are told a question is open
    EXPECT_FALSE(spell->getCastModesChosen());
    ASSERT_NE(game->getPendingResolve(), nullptr);

    // The spell can't resolve before its modes are chosen.
    GameEventStorage early;
    EXPECT_NE(resolve(players[0], spell, early), Response::RespOk);
    EXPECT_TRUE(refusalOf(early).contains("modes first")) << refusalOf(early).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);

    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1}, ges2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(spell->getCastModesChosen());
    EXPECT_EQ(spell->getCastModes(), QStringList{"DBPutCounter"});
    EXPECT_TRUE(spell->getAnnotation().contains("Chosen mode: Put a +1/+1 counter")) << spell->getAnnotation().toStdString();
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, foe), Response::RespOk);

    // An opponent responds while the spell is on the stack: their spell asks and resolves first, ours is untouched.
    GameEventStorage respond;
    Server_Card *twin = castFromHand(game, players[1], "Test Twin", respond);
    ASSERT_NE(twin, nullptr);
    EXPECT_TRUE(spell->getCastModesChosen());
    const Event_PromptRequest twinAsk = requestOf(respond);
    ASSERT_EQ(twinAsk.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    GameEventStorage twinAnswer;
    ASSERT_EQ(answer(players[1], twinAsk.prompt().prompt_id(), {0, 1}, twinAnswer), Response::RespOk);
    const int foeHand = zone(players[1], ZoneNames::HAND)->getCards().size();
    GameEventStorage twinResolve;
    ASSERT_EQ(resolve(players[1], twin, twinResolve), Response::RespOk) << refusalOf(twinResolve).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr); // modes were stored at cast: nothing asked at resolution
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), foeHand + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);

    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], spell, ges3), Response::RespOk) << refusalOf(ges3).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr); // no second question at resolution
    EXPECT_EQ(countOf(bear, "P1P1"), 1);
    EXPECT_EQ(foe->getDamage(), 3);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_FALSE(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getCastModesChosen());
    EXPECT_FALSE(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getAnnotation().contains("Chosen mode"));

    // Undoing the resolve puts the spell back with the mode it was cast with.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
    Server_Card *back = zone(players[0], ZoneNames::STACK)->getCards().last();
    EXPECT_TRUE(back->getCastModesChosen());
    EXPECT_EQ(back->getCastModes(), QStringList{"DBPutCounter"});
    EXPECT_TRUE(back->getAnnotation().contains("Chosen mode"));
}

TEST_F(ModesAtCastTest, TargetBecomingIllegalIsRefusedByTheExistingRules)
{
    NEED_FORGE();
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    Server_Card *foe = put(players[1], "Test Bear", ZoneNames::TABLE);
    foe->setPT("2/2");
    GameEventStorage ges;
    Server_Card *spell = castFromHand(game, players[0], "Archdruid's Charm", ges);
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1}, ges2), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, foe), Response::RespOk);
    // The opponent's creature leaves before the spell resolves.
    Server_CardZone *table = zone(players[1], ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(foe->getId());
    GameEventStorage away;
    ASSERT_EQ(players[1]->moveCard(away, table, {&move}, zone(players[1], ZoneNames::GRAVE), 0, 0), Response::RespOk);
    GameEventStorage ges3;
    const Response::ResponseCode result = resolve(players[0], spell, ges3);
    // The existing target rules apply unchanged: the arrow to the departed creature is gone, so the resolve is refused
    // for the missing target, nothing is asked again, and the spell stays on the stack with the mode it was cast with.
    EXPECT_NE(result, Response::RespOk);
    EXPECT_TRUE(refusalOf(ges3).contains("2 targets")) << refusalOf(ges3).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countOf(bear, "P1P1"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_TRUE(spell->getCastModesChosen());
}

TEST_F(ModesAtCastTest, SecondCharmTakingNoTargetsAndUndoOfTheCast)
{
    NEED_FORGE();
    startGame();
    GameEventStorage ges;
    Server_Card *spell = castFromHand(game, players[0], "Family Reunion", ges);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, ges2), Response::RespOk);
    ASSERT_TRUE(spell->getCastModesChosen());
    ASSERT_EQ(spell->getCastModes().size(), 1);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], spell, ges3), Response::RespOk) << refusalOf(ges3).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    Server_Card *back = zone(players[0], ZoneNames::STACK)->getCards().last();
    EXPECT_TRUE(back->getCastModesChosen());

    // Taking the cast back (moving the card to the hand) forgets the mode and its text; casting again asks again.
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    CardToMove move;
    move.set_card_id(back->getId());
    GameEventStorage ret;
    ASSERT_EQ(players[0]->moveCard(ret, stack, {&move}, zone(players[0], ZoneNames::HAND), 0, 0), Response::RespOk);
    Server_Card *inHand = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        inHand = card->getName() == "Family Reunion" ? card : inHand;
    }
    ASSERT_NE(inHand, nullptr);
    EXPECT_FALSE(inHand->getCastModesChosen());
    EXPECT_FALSE(inHand->getAnnotation().contains("Chosen mode"));
    GameEventStorage again;
    Server_Card *recast = castFromHand(game, players[0], "Family Reunion", again);
    ASSERT_NE(recast, nullptr);
    EXPECT_EQ(requestOf(again).prompt().kind(), ServerInfo_Prompt::PICK_MODE);
}

TEST_F(ModesAtCastTest, CancelledCastQuestionFallsBackToAskingAtResolve)
{
    startGame();
    GameEventStorage ges;
    Server_Card *spell = castFromHand(game, players[0], "Test Twin", ges);
    ASSERT_NE(spell, nullptr);
    Command_PromptResponse cancel;
    cancel.set_prompt_id(requestOf(ges).prompt().prompt_id());
    cancel.set_cancel(true);
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdPromptResponse(cancel, rc, ges2), Response::RespOk);
    EXPECT_FALSE(spell->getCastModesChosen());
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], spell, ges3), Response::RespOk);
    EXPECT_EQ(requestOf(ges3).prompt().kind(), ServerInfo_Prompt::PICK_MODE); // asked at resolution, as before
}

TEST_F(ModesAtCastTest, ManualGameAsksNothingAtCast)
{
    automate = false;
    startGame();
    GameEventStorage ges;
    Server_Card *spell = castFromHand(game, players[0], "Test Twin", ges);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(spell->getCastModesChosen());
    EXPECT_EQ(requestOf(ges).prompt().prompt_id(), 0u);
    EXPECT_TRUE(spell->getAnnotation().isEmpty());
}

TEST_F(ModesAtCastTest, CastingAnOrdinaryPermanentSpellOnlyPutsItOnTheStack)
{
    startGame();
    GameEventStorage ges;
    Server_Card *bear = castFromHand(game, players[0], "Test Bear", ges);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1); // the cast-time probe never resolves it
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
}
