/** @file t8_738_geths_summons_test.cpp
 *  @brief T8-738: Geth's Summons counts its corrupted opponents as it is cast (CR 601.2c): `TargetMax$ OneEach` reads
 * that cast-time snapshot, and each target is judged again as the spell resolves (CR 608.2b). Real Forge script
 * (FORGE_CARDSFOLDER; skipped when unset).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

/// The real script of @p file ("g/geths_summons.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

/// The reasons the dump would list for @p file, or "(no script)".
QStringList dumpReasons(const QString &file)
{
    const QString text = realScript(file);
    if (text.isEmpty()) {
        return {QStringLiteral("(no script)")};
    }
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &a : support.abilities) {
        if (!a.supported) {
            for (const QString &why : a.reasons) {
                reasons.append(a.source + QStringLiteral(" ") + why);
            }
        }
    }
    return reasons;
}

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // A permanent that copies each spell its controller casts (CR 707.10).
    {"echo", "Name:Test Echo\nManaCost:2\nTypes:Enchantment\n"
             "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
             "Execute$ TrigCopy\n"
             "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | AILogic$ Always\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Geth's Summons", "Test Bear", "Test Echo"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8738Test : public ::testing::Test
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
        if (realScript("g/geths_summons.txt").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const char *file : {"g/geths_summons.txt"}) {
            server.library.addScript(file, realScript(file));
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

    ResponseContainer commandRc{0};
    unsigned promptId = 0; ///< the prompt the last command opened (0 when none)

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        promptId = 0;
        const Response::ResponseCode response = player->processGameCommand(command, commandRc, ges);
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
                promptId = item->getGameEvent().GetExtension(Event_PromptRequest::ext).prompt().prompt_id();
            }
        }
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// A card of that name enters the battlefield by a move command from the hand.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        EXPECT_EQ(moveCmd(player, card, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        return zone(player, ZoneNames::TABLE)->getCard(card->getId());
    }

    static int counters(const Server_Card *card)
    {
        int total = 0;
        if (card) {
            for (int n : card->getCounters()) {
                total += n;
            }
        }
        return total;
    }

    static int offers(Server_Player *player)
    {
        int n = 0;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            n += card->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    static int size(Server_Player *player, const char *name)
    {
        return zone(player, name)->getCards().size();
    }

    /// The offered trigger token on @p player's stack, if any.
    static Server_Card *offerOf(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Enters @p name and resolves its ETB offer, so any Effect it makes is running.
    Server_Card *enterAndSettle(Server_Player *player, const QString &name)
    {
        Server_Card *card = enter(player, name);
        Server_Card *offer = offerOf(player);
        EXPECT_NE(offer, nullptr);
        if (offer) {
            EXPECT_EQ(resolveCmd(player, offer), Response::RespOk);
        }
        return card;
    }
};

// The card's reasons for staying manual are gone once the count and the target check are both judged correctly.
TEST(GethsSummons, IsSupported)
{
    if (realScript("g/geths_summons.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_TRUE(dumpReasons("g/geths_summons.txt").isEmpty());
}

class GethsSummonsTest : public T8738Test
{
protected:
    void poison(int who, int n)
    {
        players[who]->getCounters().value(players[who]->getPoisonCounterId())->setCount(n);
    }

    Response::ResponseCode arrowTo(Server_Card *spell, Server_Player *owner, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(players[0]->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(owner->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_target_card_id(target->getId());
        return send(players[0], command);
    }

    /// Resolves the spell; the controller's one split of the arrows between the two links (the first arrow, the
    /// caster's own creature, goes to the first link) is answered when asked.
    void resolveSpell(Server_Card *spell)
    {
        ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
        if (promptId != 0) {
            Command_PromptResponse cmd;
            cmd.set_prompt_id(promptId);
            cmd.add_option(0);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
        }
    }

    Server_Card *cast()
    {
        Server_Card *spell = put(players[0], "Geth's Summons", ZoneNames::HAND);
        EXPECT_EQ(moveCmd(players[0], spell, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        return zone(players[0], ZoneNames::STACK)->getCards().first();
    }
};

TEST_F(GethsSummonsTest, TwoCorruptedOpponentsGiveTwoExtraTargets)
{
    startGame();
    poison(1, 3);
    poison(2, 4);
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *second = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = cast();
    EXPECT_EQ(spell->getRememberedPlayers().size(), 2);
    ASSERT_EQ(arrowTo(spell, players[0], own), Response::RespOk);
    ASSERT_EQ(arrowTo(spell, players[1], first), Response::RespOk);
    ASSERT_EQ(arrowTo(spell, players[2], second), Response::RespOk);
    resolveSpell(spell);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 3);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), 0);
}

// The count of targets is the cast-time count (two), whatever the board says as the spell resolves; the opponent the
// spell remembered is still one of the players it was cast against, so their creature is a legal target.
TEST_F(GethsSummonsTest, TheTargetCountIsNotRecountedWhenAnOpponentLosesPoison)
{
    startGame();
    poison(1, 3);
    poison(2, 3);
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *second = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = cast();
    ASSERT_EQ(arrowTo(spell, players[0], own), Response::RespOk);
    ASSERT_EQ(arrowTo(spell, players[1], first), Response::RespOk);
    ASSERT_EQ(arrowTo(spell, players[2], second), Response::RespOk);
    poison(2, 0);
    resolveSpell(spell);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 3);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), 0);
}

// An opponent who was not corrupted when the spell was cast gives no target: their creature is an illegal target and
// is not returned, while the spell still resolves for its other targets.
TEST_F(GethsSummonsTest, AnIllegalTargetIsNotReturnedButTheOthersAre)
{
    startGame();
    poison(1, 3);
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *second = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = cast();
    ASSERT_EQ(arrowTo(spell, players[0], own), Response::RespOk);
    ASSERT_EQ(arrowTo(spell, players[2], second), Response::RespOk);
    resolveSpell(spell);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), 1);
}

TEST_F(GethsSummonsTest, UndoingTheCastClearsTheSnapshot)
{
    startGame();
    poison(1, 3);
    Server_Card *spell = cast();
    ASSERT_EQ(spell->getRememberedPlayers(), QList<int>{players[1]->getPlayerId()});
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(spell->getRememberedPlayers().isEmpty());
    EXPECT_FALSE(spell->isRememberedKnown());
}

/// The second targeted link's slot, asked the way the client asks.
static Response_ValidTargets
askTargets(Server_Game *game, Server_Player *caster, rules::CardScriptLibrary &library, Server_Card *spell)
{
    Response_ValidTargets out;
    CardEffectResolver(game, caster, library).validTargets(spell, out);
    return out;
}

static bool slotHas(const Response_ValidTargets &out, int slot, Server_Player *owner, Server_Card *card, bool unknown)
{
    const auto &slotOut = out.target_slots(slot);
    const auto &refs = unknown ? slotOut.unknown_cards() : slotOut.legal_cards();
    for (const auto &ref : refs) {
        if (ref.player_id() == owner->getPlayerId() && ref.card_id() == card->getId()) {
            return true;
        }
    }
    return false;
}

// CR 601.2c: the query reads the cast-time snapshot: a player who lost poison is still a legal pick, one who gained
// it after the cast is not, and neither is left "unknown".
TEST_F(GethsSummonsTest, ValidTargetsReadTheCastSnapshotNotTheBoard)
{
    startGame();
    poison(1, 3);
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *second = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = cast();
    poison(1, 0);
    poison(2, 5);
    const Response_ValidTargets out = askTargets(game, players[0], server.library, spell);
    ASSERT_GE(out.target_slots_size(), 2);
    EXPECT_TRUE(slotHas(out, 1, players[1], first, false));
    EXPECT_FALSE(slotHas(out, 1, players[1], first, true));
    EXPECT_FALSE(slotHas(out, 1, players[2], second, false));
    EXPECT_FALSE(slotHas(out, 1, players[2], second, true));
}

// Nobody corrupted as the spell was cast: no extra target, even if an opponent is corrupted by resolution.
TEST_F(GethsSummonsTest, NoCorruptedOpponentGivesNoExtraTargetEvenIfPoisonedLater)
{
    startGame();
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *second = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = cast();
    poison(2, 4);
    const Response_ValidTargets out = askTargets(game, players[0], server.library, spell);
    for (int slot = 0; slot < out.target_slots_size(); ++slot) {
        EXPECT_FALSE(slotHas(out, slot, players[2], second, false));
    }
    ASSERT_EQ(arrowTo(spell, players[0], own), Response::RespOk);
    resolveSpell(spell);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), 1);
}

// CR 707.10: a copy of a cast Geth's Summons keeps the original's targets and its cast-time snapshot, so it resolves
// for the same opponents and the target check never reads the live board.
TEST_F(GethsSummonsTest, ACopyKeepsTheCastTimeTargetsAndSnapshot)
{
    startGame();
    poison(1, 3);
    poison(2, 4);
    enter(players[0], "Test Echo");
    Server_Card *own = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *second = put(players[2], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = cast();
    ASSERT_EQ(arrowTo(spell, players[0], own), Response::RespOk);
    ASSERT_EQ(arrowTo(spell, players[1], first), Response::RespOk);
    ASSERT_EQ(arrowTo(spell, players[2], second), Response::RespOk);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    Server_Card *copy = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card != spell && !card->isOfferedTrigger() && card->getName() == spell->getName()) {
            copy = card;
        }
    }
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->getRememberedPlayers(), spell->getRememberedPlayers());
    EXPECT_TRUE(copy->isRememberedKnown());
    poison(1, 0);
    resolveSpell(copy);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 4); // Echo and the three creatures the copy returns
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), 0);
}

} // namespace
