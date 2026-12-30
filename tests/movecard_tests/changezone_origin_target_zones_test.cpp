/** @file changezone_origin_target_zones_test.cpp
 *  @brief ChangeZone target zones follow the link's Origin$: a battlefield-origin link offers only battlefield cards,
 *         not graveyard cards; real Chains of Custody, Ossification and Restoration Angel scripts; prompt zones match
 *         the legal-target query for every origin; stale prompt picks are refused at pick time.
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

#include <QFile>
#include <QSet>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"stackspell", "Name:Test Stack Spell\nManaCost:U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // A battlefield-origin ETB trigger: the offered target must be on the battlefield only.
    {"custodian",
     "Name:Test Custodian\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile | "
     "TriggerDescription$ When CARDNAME enters, exile target creature an opponent controls.\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl | "
     "TgtPrompt$ Select target creature an opponent controls\n"},
    // A battlefield-origin spell with an arrow: exercises the spell's own target check and undo.
    {"exile",
     "Name:Test Exile Spell\nManaCost:W\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
     "TgtPrompt$ Select target creature\n"},
    // Guard scripts: one prompt (ETB trigger) and one query (sorcery) for each origin.
    {"guard_etb_battlefield",
     "Name:Guard ETB Battlefield\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChange\n"
     "SVar:TrigChange:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature\n"},
    {"guard_query_battlefield",
     "Name:Guard Query Battlefield\nManaCost:W\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature\n"},
    {"guard_etb_graveyard",
     "Name:Guard ETB Graveyard\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChange\n"
     "SVar:TrigChange:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature\n"},
    {"guard_query_graveyard",
     "Name:Guard Query Graveyard\nManaCost:W\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature\n"},
    {"guard_etb_exile",
     "Name:Guard ETB Exile\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChange\n"
     "SVar:TrigChange:DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Creature\n"},
    {"guard_query_exile",
     "Name:Guard Query Exile\nManaCost:W\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Exile | Destination$ Battlefield | ValidTgts$ Creature\n"},
    {"guard_etb_stack",
     "Name:Guard ETB Stack\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChange\n"
     "SVar:TrigChange:DB$ ChangeZone | Origin$ Stack | Destination$ Hand | ValidTgts$ Card.inZoneStack | "
     "TgtZone$ Stack\n"},
    {"guard_query_stack",
     "Name:Guard Query Stack\nManaCost:U\nTypes:Instant\n"
     "A:SP$ ChangeZone | Origin$ Stack | Destination$ Hand | ValidTgts$ Card.inZoneStack | TgtZone$ Stack\n"},
    {"guard_etb_mixed",
     "Name:Guard ETB Mixed\nManaCost:2\nTypes:Creature Human\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChange\n"
     "SVar:TrigChange:DB$ ChangeZone | Origin$ Battlefield,Stack | Destination$ Hand | "
     "ValidTgts$ Permanent.nonLand+OppCtrl,Card.inZoneStack+OppCtrl | TgtZone$ Battlefield,Stack\n"},
    {"guard_query_mixed",
     "Name:Guard Query Mixed\nManaCost:U\nTypes:Instant\n"
     "A:SP$ ChangeZone | Origin$ Battlefield,Stack | Destination$ Hand | "
     "ValidTgts$ Permanent.nonLand+OppCtrl,Card.inZoneStack+OppCtrl | TgtZone$ Battlefield,Stack\n"},
};

QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

std::string makeDeck()
{
    DeckList deck;
    const QStringList names = {
        QStringLiteral("Test Bear"),
        QStringLiteral("Test Stack Spell"),
        QStringLiteral("Forest"),
        QStringLiteral("Test Custodian"),
        QStringLiteral("Test Exile Spell"),
        QStringLiteral("Chains of Custody"),
        QStringLiteral("Ossification"),
        QStringLiteral("Restoration Angel"),
        QStringLiteral("Grizzly Bears"),
        QStringLiteral("Guard ETB Battlefield"),
        QStringLiteral("Guard Query Battlefield"),
        QStringLiteral("Guard ETB Graveyard"),
        QStringLiteral("Guard Query Graveyard"),
        QStringLiteral("Guard ETB Exile"),
        QStringLiteral("Guard Query Exile"),
        QStringLiteral("Guard ETB Stack"),
        QStringLiteral("Guard Query Stack"),
        QStringLiteral("Guard ETB Mixed"),
        QStringLiteral("Guard Query Mixed"),
    };
    for (const QString &name : names) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard(QStringLiteral("Test Bear"), "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneOriginTargetZonesTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    QString chainsOfCustody;
    QString ossification;
    QString restorationAngel;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        chainsOfCustody = realScript(QStringLiteral("c/chains_of_custody.txt"));
        ossification = realScript(QStringLiteral("o/ossification.txt"));
        restorationAngel = realScript(QStringLiteral("r/restoration_angel.txt"));
        const QString grizzlyBears = realScript(QStringLiteral("g/grizzly_bears.txt"));
        const QString forest = realScript(QStringLiteral("f/forest.txt"));
        if (!chainsOfCustody.isEmpty()) {
            server.library.addScript(QStringLiteral("chains_of_custody"), chainsOfCustody);
        }
        if (!ossification.isEmpty()) {
            server.library.addScript(QStringLiteral("ossification"), ossification);
        }
        if (!restorationAngel.isEmpty()) {
            server.library.addScript(QStringLiteral("restoration_angel"), restorationAngel);
        }
        if (!grizzlyBears.isEmpty()) {
            server.library.addScript(QStringLiteral("grizzly_bears"), grizzlyBears);
        }
        if (!forest.isEmpty()) {
            server.library.addScript(QStringLiteral("forest"), forest);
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

    static int count(Server_Player *player, const char *zoneName, const QString &name = {})
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += name.isEmpty() || card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// Moves the first card called @p name from @p player's library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *dest = zone(player, to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = dest->getCards();
            CardToMove move;
            move.set_card_id(i); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
            for (Server_Card *moved : dest->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p name from @p player's library to their hand, then enters it onto the battlefield by a game command
    /// (as a client does), so its enters triggers are offered.
    Server_Card *enterFromHand(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = put(player, name, ZoneNames::HAND);
        EXPECT_NE(inHand, nullptr);
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return findIn(player, ZoneNames::TABLE, name);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode answer(Server_Player *player, unsigned promptId, int option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response_ValidTargets query(Server_Player *caster, const Server_Card *spell)
    {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdQueryValidTargets(cmd, rc, ges), Response::RespOk);
        const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
        EXPECT_NE(re, nullptr);
        return re ? *re : Response_ValidTargets{};
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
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

    static int closedCount(const GameEventStorage &ges, Event_PromptClosed::Reason reason)
    {
        int n = 0;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            n += event.HasExtension(Event_PromptClosed::ext) &&
                         event.GetExtension(Event_PromptClosed::ext).reason() == reason
                     ? 1
                     : 0;
        }
        return n;
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }

    /// The one offered trigger on @p player's stack, or null.
    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Resolves @p card (an offered trigger) with no arrow and returns the opened prompt request; @p ges keeps the
    /// events of the resolve that opened it.
    Event_PromptRequest openTargetPrompt(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        EXPECT_EQ(resolve(player, card, ges), Response::RespOk) << refusalOf(ges).toStdString();
        const Event_PromptRequest request = requestOf(ges);
        EXPECT_TRUE(request.has_prompt());
        EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
        return request;
    }

    /// The unique zones the prompt's card options name.
    static QStringList promptZones(const Event_PromptRequest &request)
    {
        QSet<QString> zones;
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            const QString zoneName = QString::fromStdString(request.prompt().options(i).zone_name());
            if (!zoneName.isEmpty()) {
                zones.insert(zoneName);
            }
        }
        QStringList sorted = zones.values();
        sorted.sort();
        return sorted;
    }

    static QStringList targetZonesOf(const Response_ValidTargets &res)
    {
        QSet<QString> zones;
        for (int i = 0; i < res.target_zones_size(); ++i) {
            zones.insert(QString::fromStdString(res.target_zones(i)));
        }
        QStringList sorted = zones.values();
        sorted.sort();
        return sorted;
    }

    /// Puts a matching creature in every zone a prompt/query could look at, a non-creature spell on the stack, and
    /// checks that the prompt's zones equal the legal-target query's scanned zones for the same ChangeZone link.
    void checkGuardCase(const QString &etbName,
                        const QString &queryName,
                        const QStringList &expectedPromptZones,
                        bool stackTarget)
    {
        Server_Player *caster = players[0];
        Server_Player *opponent = players[1];
        // Cards that match the Creature selectors in every non-stack zone.
        put(opponent, QStringLiteral("Test Bear"), ZoneNames::TABLE);
        put(opponent, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
        put(opponent, QStringLiteral("Test Bear"), ZoneNames::EXILE);
        if (stackTarget) {
            put(opponent, QStringLiteral("Test Stack Spell"), ZoneNames::STACK);
            put(caster, QStringLiteral("Guard Query Stack"), ZoneNames::STACK);
            put(caster, QStringLiteral("Guard Query Mixed"), ZoneNames::STACK);
        }
        // Prompt path: enter the trigger creature and resolve its offer without an arrow.
        Server_Card *entered = enterFromHand(caster, etbName);
        ASSERT_NE(entered, nullptr);
        Server_Card *offer = offerOn(caster);
        ASSERT_NE(offer, nullptr) << "no trigger offered for " << etbName.toStdString();
        GameEventStorage promptGes;
        const Event_PromptRequest request = openTargetPrompt(caster, offer, promptGes);
        EXPECT_EQ(promptZones(request), expectedPromptZones)
            << etbName.toStdString() << " prompt options=" << request.prompt().DebugString();

        // Query path: a spell with the same ChangeZone link answers target_zones.
        Server_Card *querySpell = put(caster, queryName, ZoneNames::STACK);
        ASSERT_NE(querySpell, nullptr);
        const Response_ValidTargets res = query(caster, querySpell);
        ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();
        EXPECT_EQ(targetZonesOf(res), expectedPromptZones) << queryName.toStdString() << res.DebugString();
    }
};

} // namespace

TEST_F(ChangeZoneOriginTargetZonesTest, BattlefieldOriginPromptOffersOnlyTheBattlefieldCard)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    Server_Card *tableBear = put(opponent, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *graveBear = put(opponent, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(tableBear, nullptr);
    ASSERT_NE(graveBear, nullptr);

    Server_Card *custodian = enterFromHand(caster, QStringLiteral("Test Custodian"));
    ASSERT_NE(custodian, nullptr);
    Server_Card *offer = offerOn(caster);
    ASSERT_NE(offer, nullptr);

    GameEventStorage asked;
    const Event_PromptRequest request = openTargetPrompt(caster, offer, asked);
    ASSERT_EQ(request.prompt().options_size(), 1) << request.prompt().DebugString();
    EXPECT_EQ(request.prompt().options(0).zone_name(), ZoneNames::TABLE);
    EXPECT_EQ(request.prompt().options(0).card_id(), tableBear->getId());
    EXPECT_EQ(request.prompt().options(0).card().name(), tableBear->getName().toStdString());
    EXPECT_FALSE(count(opponent, ZoneNames::EXILE, "Test Bear")) << "nothing moves before the answer";

    GameEventStorage done;
    ASSERT_EQ(answer(caster, request.prompt().prompt_id(), 0, done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(opponent, ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(graveBear->getZone()->getName(), QString::fromLatin1(ZoneNames::GRAVE))
        << "the graveyard card was not offered and stays there";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(opponent, ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(graveBear->getZone()->getName(), QString::fromLatin1(ZoneNames::GRAVE));
}

TEST_F(ChangeZoneOriginTargetZonesTest, BattlefieldOriginSpellExilesTheBattlefieldTargetAndUndoesIt)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    Server_Card *tableBear = put(opponent, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *graveBear = put(opponent, QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(tableBear, nullptr);
    ASSERT_NE(graveBear, nullptr);
    Server_Card *spell = put(caster, QStringLiteral("Test Exile Spell"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);

    // The legal-target query lists the battlefield bear and its only zone is the battlefield.
    const Response_ValidTargets res = query(caster, spell);
    ASSERT_EQ(res.status(), Response_ValidTargets::OK) << res.reason();
    EXPECT_EQ(targetZonesOf(res), QStringList{QStringLiteral("table")});
    bool sawTableBear = false;
    bool sawGraveBear = false;
    for (const auto &ref : res.legal_cards()) {
        if (ref.player_id() == opponent->getPlayerId() && ref.card_id() == tableBear->getId()) {
            sawTableBear = true;
        }
        if (ref.player_id() == opponent->getPlayerId() && ref.card_id() == graveBear->getId()) {
            sawGraveBear = true;
        }
    }
    EXPECT_TRUE(sawTableBear);
    EXPECT_FALSE(sawGraveBear);

    ASSERT_EQ(arrow(caster, spell, tableBear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(opponent, ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(graveBear->getZone()->getName(), QString::fromLatin1(ZoneNames::GRAVE));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(opponent, ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(count(caster, ZoneNames::STACK, "Test Exile Spell"), 1);
}

TEST_F(ChangeZoneOriginTargetZonesTest, AStalePromptPickIsRefusedAtPickTime)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    Server_Card *tableBear = put(opponent, QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(tableBear, nullptr);

    Server_Card *custodian = enterFromHand(caster, QStringLiteral("Test Custodian"));
    ASSERT_NE(custodian, nullptr);
    Server_Card *offer = offerOn(caster);
    ASSERT_NE(offer, nullptr);
    GameEventStorage asked;
    const Event_PromptRequest request = openTargetPrompt(caster, offer, asked);
    ASSERT_EQ(request.prompt().options_size(), 1);

    // The offered card leaves the battlefield while the prompt is open: the answer is stale.
    CardToMove move;
    move.set_card_id(tableBear->getId());
    GameEventStorage moved;
    ASSERT_EQ(opponent->moveCard(moved, zone(opponent, ZoneNames::TABLE), {&move},
                                 zone(opponent, ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(tableBear->getZone()->getName(), QString::fromLatin1(ZoneNames::GRAVE));

    GameEventStorage refused;
    EXPECT_NE(answer(caster, request.prompt().prompt_id(), 0, refused), Response::RespOk);
    EXPECT_EQ(closedCount(refused, Event_PromptClosed::STALE), 1);
    EXPECT_TRUE(refusalOf(refused).contains(QStringLiteral("no longer fits the board")))
        << refusalOf(refused).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(opponent, ZoneNames::EXILE, "Test Bear"), 0);
}

TEST_F(ChangeZoneOriginTargetZonesTest, GuardBattlefieldOriginPromptZonesMatchLegalTargets)
{
    startGame();
    checkGuardCase(QStringLiteral("Guard ETB Battlefield"), QStringLiteral("Guard Query Battlefield"),
                   {QStringLiteral("table")}, false);
}

TEST_F(ChangeZoneOriginTargetZonesTest, GuardGraveyardOriginPromptZonesMatchLegalTargets)
{
    startGame();
    checkGuardCase(QStringLiteral("Guard ETB Graveyard"), QStringLiteral("Guard Query Graveyard"),
                   {QStringLiteral("grave")}, false);
}

TEST_F(ChangeZoneOriginTargetZonesTest, GuardExileOriginPromptZonesMatchLegalTargets)
{
    startGame();
    checkGuardCase(QStringLiteral("Guard ETB Exile"), QStringLiteral("Guard Query Exile"),
                   {QString::fromLatin1(ZoneNames::EXILE)}, false);
}

TEST_F(ChangeZoneOriginTargetZonesTest, GuardStackOriginPromptZonesMatchLegalTargets)
{
    startGame();
    checkGuardCase(QStringLiteral("Guard ETB Stack"), QStringLiteral("Guard Query Stack"),
                   {QStringLiteral("stack")}, true);
}

TEST_F(ChangeZoneOriginTargetZonesTest, GuardMixedOriginPromptZonesMatchLegalTargets)
{
    startGame();
    checkGuardCase(QStringLiteral("Guard ETB Mixed"), QStringLiteral("Guard Query Mixed"),
                   {QStringLiteral("stack"), QStringLiteral("table")}, true);
}

TEST_F(ChangeZoneOriginTargetZonesTest, ChainsOfCustodyPromptExcludesGraveyardCards)
{
    if (chainsOfCustody.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    Server_Card *host = put(caster, QStringLiteral("Grizzly Bears"), ZoneNames::TABLE);
    Server_Card *tableBear = put(opponent, QStringLiteral("Grizzly Bears"), ZoneNames::TABLE);
    Server_Card *graveBear = put(opponent, QStringLiteral("Grizzly Bears"), ZoneNames::GRAVE);
    ASSERT_NE(host, nullptr);
    ASSERT_NE(tableBear, nullptr);
    ASSERT_NE(graveBear, nullptr);

    Server_Card *aura = put(caster, QStringLiteral("Chains of Custody"), ZoneNames::STACK);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrow(caster, aura, host), Response::RespOk);
    GameEventStorage entered;
    ASSERT_EQ(resolve(caster, aura, entered), Response::RespOk) << refusalOf(entered).toStdString();
    Server_Card *offer = offerOn(caster);
    ASSERT_NE(offer, nullptr);

    GameEventStorage asked;
    const Event_PromptRequest request = openTargetPrompt(caster, offer, asked);
    ASSERT_EQ(request.prompt().options_size(), 1) << request.prompt().DebugString();
    EXPECT_EQ(request.prompt().options(0).card_id(), tableBear->getId());
    EXPECT_EQ(request.prompt().options(0).zone_name(), ZoneNames::TABLE);

    GameEventStorage done;
    ASSERT_EQ(answer(caster, request.prompt().prompt_id(), 0, done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::EXILE, "Grizzly Bears"), 1);
    EXPECT_EQ(graveBear->getZone()->getName(), QString::fromLatin1(ZoneNames::GRAVE));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(count(opponent, ZoneNames::TABLE, "Grizzly Bears"), 1);
    EXPECT_EQ(count(opponent, ZoneNames::EXILE, "Grizzly Bears"), 0);
}

TEST_F(ChangeZoneOriginTargetZonesTest, OssificationPromptExcludesGraveyardCards)
{
    if (ossification.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    Server_Card *land = put(caster, QStringLiteral("Forest"), ZoneNames::TABLE);
    Server_Card *tableBear = put(opponent, QStringLiteral("Grizzly Bears"), ZoneNames::TABLE);
    Server_Card *graveBear = put(opponent, QStringLiteral("Grizzly Bears"), ZoneNames::GRAVE);
    ASSERT_NE(land, nullptr);
    ASSERT_NE(tableBear, nullptr);
    ASSERT_NE(graveBear, nullptr);

    Server_Card *aura = put(caster, QStringLiteral("Ossification"), ZoneNames::STACK);
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrow(caster, aura, land), Response::RespOk);
    GameEventStorage entered;
    ASSERT_EQ(resolve(caster, aura, entered), Response::RespOk) << refusalOf(entered).toStdString();
    Server_Card *offer = offerOn(caster);
    ASSERT_NE(offer, nullptr);

    GameEventStorage asked;
    const Event_PromptRequest request = openTargetPrompt(caster, offer, asked);
    ASSERT_EQ(request.prompt().options_size(), 1) << request.prompt().DebugString();
    EXPECT_EQ(request.prompt().options(0).card_id(), tableBear->getId());
    EXPECT_EQ(request.prompt().options(0).zone_name(), ZoneNames::TABLE);

    GameEventStorage done;
    ASSERT_EQ(answer(caster, request.prompt().prompt_id(), 0, done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(count(opponent, ZoneNames::EXILE, "Grizzly Bears"), 1);
    EXPECT_EQ(graveBear->getZone()->getName(), QString::fromLatin1(ZoneNames::GRAVE));
}

TEST_F(ChangeZoneOriginTargetZonesTest, RestorationAngelPromptExcludesGraveyardCards)
{
    if (restorationAngel.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER";
    }
    startGame();
    Server_Player *caster = players[0];
    Server_Card *ownBear = put(caster, QStringLiteral("Grizzly Bears"), ZoneNames::TABLE);
    Server_Card *graveBear = put(caster, QStringLiteral("Grizzly Bears"), ZoneNames::GRAVE);
    ASSERT_NE(ownBear, nullptr);
    ASSERT_NE(graveBear, nullptr);

    Server_Card *angel = put(caster, QStringLiteral("Restoration Angel"), ZoneNames::STACK);
    ASSERT_NE(angel, nullptr);
    GameEventStorage entered;
    ASSERT_EQ(resolve(caster, angel, entered), Response::RespOk) << refusalOf(entered).toStdString();
    Server_Card *offer = offerOn(caster);
    ASSERT_NE(offer, nullptr);

    GameEventStorage asked;
    const Event_PromptRequest request = openTargetPrompt(caster, offer, asked);
    ASSERT_EQ(request.prompt().options_size(), 1) << request.prompt().DebugString();
    EXPECT_EQ(request.prompt().options(0).card_id(), ownBear->getId());
    EXPECT_EQ(request.prompt().options(0).zone_name(), ZoneNames::TABLE);

    GameEventStorage done;
    ASSERT_EQ(answer(caster, request.prompt().prompt_id(), 0, done), Response::RespOk) << refusalOf(done).toStdString();
    EXPECT_EQ(graveBear->getZone()->getName(), QString::fromLatin1(ZoneNames::GRAVE));
    EXPECT_EQ(count(caster, ZoneNames::TABLE, "Grizzly Bears"), 1) << "the battlefield bear blinked back";
    EXPECT_EQ(count(caster, ZoneNames::GRAVE, "Grizzly Bears"), 1) << "the graveyard bear stayed there";
}
