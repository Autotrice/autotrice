/** @file changezone_attach_control_test.cpp
 *  @brief Q2d: ChangeZone AttachedTo, GainControl from hidden zones, counters on exiled cards.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_effect_statics.h"
#include "game/server_player.h"
#include "game/server_sba.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"aura", "Name:Test Aura\nManaCost:R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"},
    // A creature that returns a targeted Aura from a graveyard attached to itself (Magnetic Snuffler).
    {"host",
     "Name:Test Host\nManaCost:2\nTypes:Creature Golem\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Aura | "
     "AttachedTo$ Self\n"},
    // Magnetic Snuffler returning Blackblade Reforged (a limited equip cost and a plain one).
    {"snuffler",
     "Name:Test Snuffler\nManaCost:5\nTypes:Artifact Creature Construct\nPT:4/4\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Equipment.YouOwn | "
     "AttachedTo$ Self\n"},
    {"blackblade", "Name:Test Blackblade\nManaCost:2\nTypes:Legendary Artifact Equipment\n"
                   "K:Equip:3:Creature.YouCtrl+Legendary:legendary creature\nK:Equip:7\n"},
    // Konda's Banner: a real limit on what it can be attached to.
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Legendary Artifact Equipment\nK:Equip:2\n"
               "S:Mode$ CantAttach | ValidCard$ Card.Self | Target$ Creature.nonLegendary | Description$ CARDNAME can "
               "be attached only to a legendary creature.\n"},
    // Search the targeted player's library and take the card under the caster's control (Acquire).
    {"stealLibrary", "Name:Test Steal Library\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ValidTgts$ Opponent | "
                     "ChangeType$ Artifact | GainControl$ True\n"},
    // Take a creature from the targeted player's hand (Treacherous Urge).
    {"stealHand", "Name:Test Steal Hand\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ValidTgts$ Opponent | "
                  "ChangeType$ Creature | GainControl$ True\n"},
    // Animate Dead: an Aura that returns the graveyard card it enchants, swaps its enchant, attaches, delayed
    // sacrifice.
    {"reanimate",
     "Name:Test Reanimate\nManaCost:1 B\nTypes:Enchantment Aura\n"
     "K:Enchant:Creature.inZoneGraveyard:creature card in a graveyard\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | IsPresent$ "
     "Card.StrictlySelf "
     "| Execute$ TrigReanimate\n"
     "SVar:TrigReanimate:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ Enchanted | "
     "RememberChanged$ True | GainControl$ True | SubAbility$ DBAnimate\n"
     "SVar:DBAnimate:DB$ Animate | Defined$ Self | Keywords$ Enchant:Creature.IsRemembered:creature put onto the "
     "battlefield with CARDNAME | RemoveKeywords$ Enchant:Creature.inZoneGraveyard:creature card in a graveyard | "
     "Duration$ Permanent | SubAbility$ DBAttach\n"
     "SVar:DBAttach:DB$ Attach | Defined$ Remembered | SubAbility$ DBDelay\n"
     "SVar:DBDelay:DB$ DelayedTrigger | Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | "
     "Execute$ TrigSacrifice | RememberObjects$ RememberedLKI\n"
     "SVar:TrigSacrifice:DB$ SacrificeAll | Defined$ DelayTriggerRememberedLKI\n"
     "S:Mode$ Continuous | Affected$ Creature.EnchantedBy | AddPower$ -1 | Description$ Enchanted creature gets "
     "-1/-0.\n"},
    // Exile itself from the stack with three time counters (Arc Blade: the exile is a later link of the resolve).
    {"exileSelf", "Name:Test Exile Self\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ GainLife | LifeAmount$ 1 | SubAbility$ DBExile\n"
                  "SVar:DBExile:DB$ ChangeZone | Origin$ Stack | Destination$ Exile | WithCountersType$ TIME | "
                  "WithCountersAmount$ 3\n"},
    // Exile a targeted creature card from a graveyard with two time counters (Suspend-like).
    {"exileGrave", "Name:Test Exile Grave\nManaCost:1 B\nTypes:Sorcery\n"
                   "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Exile | "
                   "WithCountersType$ TIME | WithCountersAmount$ 2\n"},
    // Pick a card from the caster's hand and exile it with two time counters (Alaundo-like).
    {"exileHand", "Name:Test Exile Hand\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | "
                  "WithCountersType$ TIME | WithCountersAmount$ 2\n"},
    // Exile a targeted permanent with two time counters (Suspend).
    {"suspendLike", "Name:Test Suspend Like\nManaCost:1 U\nTypes:Instant\n"
                    "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                    "WithCountersType$ TIME | WithCountersAmount$ 2 | RememberChanged$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Aura", "Test Host", "Test Relic", "Test Steal Library", "Test Steal Hand",
                             "Test Exile Self", "Test Exile Grave", "Test Exile Hand", "Test Suspend Like",
                             "Test Snuffler", "Test Blackblade", "Test Banner", "Test Reanimate"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneAttachControlTest : public ::testing::Test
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

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    /// The number of counters of @p type on @p card (0 when it has none).
    static int counterOf(const Server_Card *card, const QString &type)
    {
        const QString wanted = Server_Card::normalizeCounterType(type);
        const QMap<int, QString> types = card->getCounterTypes();
        for (auto it = types.cbegin(); it != types.cend(); ++it) {
            if (it.value() == wanted) {
                return card->getCounter(it.key());
            }
        }
        return 0;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Resolves @p card through the command dispatcher, so the triggers of what entered are offered.
    Response::ResponseCode resolveAsCommand(Server_Player *player, Server_Card *card)
    {
        CommandContainer container;
        container.set_game_id(1);
        container.add_game_command()->MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->processGameCommand(container.game_command(0), rc, ges);
        ges.sendToGame(game);
        return code;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrowToPlayer(Server_Player *player, Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode arrowToCard(Server_Player *player, Server_Card *spell, Server_Card *target)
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

    static Response::ResponseCode answer(Server_Player *player, const Event_PromptRequest &request, int option)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(reply, rc, ges);
    }

    /// The option that names @p name, or -1.
    static int optionFor(const Event_PromptRequest &request, const QString &name)
    {
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            if (QString::fromStdString(request.prompt().options(i).label()) == name) {
                return i;
            }
        }
        return -1;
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

    /// Puts @p cardName from the hand onto the battlefield as a command, so its enters trigger is offered, and
    /// returns the offered trigger.
    Server_Card *enter(Server_Player *player, const QString &cardName)
    {
        Server_Card *card = put(player, cardName, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        CommandContainer container;
        container.set_game_id(1);
        Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(container.game_command(0), rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *offer : zone(player, ZoneNames::STACK)->getCards()) {
            if (offer->isOfferedTrigger()) {
                return offer;
            }
        }
        ADD_FAILURE() << "no trigger offered";
        return nullptr;
    }
};

TEST_F(ChangezoneAttachControlTest, ATargetedReturnAttachesTheAuraToTheSource)
{
    startGame();
    put(players[0], QStringLiteral("Test Aura"), ZoneNames::GRAVE);
    Server_Card *offer = enter(players[0], QStringLiteral("Test Host"));
    ASSERT_NE(offer, nullptr);
    Server_Card *aura = findIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Aura"));
    ASSERT_NE(aura, nullptr);
    ASSERT_EQ(arrowToCard(players[0], offer, aura), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    Server_Card *host = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Host"));
    Server_Card *returned = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Aura"));
    ASSERT_NE(host, nullptr);
    ASSERT_NE(returned, nullptr);
    EXPECT_EQ(returned->getParentCard(), host);
}

// "Equip legendary creature" only limits that equip ability (CR 702.6), not a return attached to the source.
TEST_F(ChangezoneAttachControlTest, AReturnAttachesALimitedEquipmentToANonlegendarySource)
{
    startGame();
    put(players[0], QStringLiteral("Test Blackblade"), ZoneNames::GRAVE);
    Server_Card *offer = enter(players[0], QStringLiteral("Test Snuffler"));
    ASSERT_NE(offer, nullptr);
    Server_Card *blade = findIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Blackblade"));
    ASSERT_NE(blade, nullptr);
    ASSERT_EQ(arrowToCard(players[0], offer, blade), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk) << noticeText(ges).toStdString();
    Server_Card *snuffler = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Snuffler"));
    Server_Card *returned = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Blackblade"));
    ASSERT_NE(snuffler, nullptr);
    ASSERT_NE(returned, nullptr) << noticeText(ges).toStdString();
    EXPECT_EQ(returned->getParentCard(), snuffler);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Blackblade")), nullptr);
    EXPECT_NE(findIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Blackblade")), nullptr);
    EXPECT_TRUE(snuffler->getAttachedCards().isEmpty());
}

// "Can be attached only to a legendary creature" is a limit for every effect: the return stays manual.
TEST_F(ChangezoneAttachControlTest, AnAttachLimitOfTheReturnedCardStaysManual)
{
    startGame();
    put(players[0], QStringLiteral("Test Banner"), ZoneNames::GRAVE);
    Server_Card *offer = enter(players[0], QStringLiteral("Test Snuffler"));
    ASSERT_NE(offer, nullptr);
    Server_Card *banner = findIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Banner"));
    ASSERT_NE(banner, nullptr);
    ASSERT_EQ(arrowToCard(players[0], offer, banner), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], offer, ges);
    EXPECT_NE(findIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Banner")), nullptr);
    EXPECT_EQ(findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Banner")), nullptr);
}

TEST_F(ChangezoneAttachControlTest, ASearchTakesTheFoundCardFromTheTargetedLibrary)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Steal Library"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << noticeText(asked).toStdString();
    const Event_PromptRequest request = requestOf(asked);
    const int relic = optionFor(request, QStringLiteral("Test Relic"));
    ASSERT_GE(relic, 0);
    ASSERT_EQ(answer(players[0], request, relic), Response::RespOk);
    EXPECT_NE(findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Relic")), nullptr);
    EXPECT_EQ(findIn(players[1], ZoneNames::TABLE, QStringLiteral("Test Relic")), nullptr);
}

TEST_F(ChangezoneAttachControlTest, AHandPickTakesTheChosenCreatureFromTheTargetsHand)
{
    startGame();
    put(players[1], QStringLiteral("Test Bear"), ZoneNames::HAND);
    Server_Card *spell = put(players[0], QStringLiteral("Test Steal Hand"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << noticeText(asked).toStdString();
    const Event_PromptRequest request = requestOf(asked);
    const int bear = optionFor(request, QStringLiteral("Test Bear"));
    ASSERT_GE(bear, 0);
    ASSERT_EQ(answer(players[0], request, bear), Response::RespOk);
    EXPECT_NE(findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);
    EXPECT_EQ(findIn(players[1], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);
}

TEST_F(ChangezoneAttachControlTest, ASpellExiledFromTheStackKeepsItsTimeCountersAndUndoBringsItBack)
{
    startGame();
    Server_Card *spell = put(players[0], QStringLiteral("Test Exile Self"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    Server_Card *exiled = findIn(players[0], ZoneNames::EXILE, QStringLiteral("Test Exile Self"));
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(counterOf(exiled, QStringLiteral("TIME")), 3);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(findIn(players[0], ZoneNames::EXILE, QStringLiteral("Test Exile Self")), nullptr);
    ASSERT_NE(findIn(players[0], ZoneNames::STACK, QStringLiteral("Test Exile Self")), nullptr);
}

TEST_F(ChangezoneAttachControlTest, ATargetedGraveyardCardIsExiledWithCounters)
{
    startGame();
    Server_Card *dead = put(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE);
    ASSERT_NE(dead, nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Test Exile Grave"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowToCard(players[0], spell, dead), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    Server_Card *exiled = findIn(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear"));
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(counterOf(exiled, QStringLiteral("TIME")), 2);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    Server_Card *back = findIn(players[0], ZoneNames::GRAVE, QStringLiteral("Test Bear"));
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(counterOf(back, QStringLiteral("TIME")), 0);
}

TEST_F(ChangezoneAttachControlTest, AHandPickExilesWithCounters)
{
    startGame();
    Server_Card *inHand = put(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Test Exile Hand"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage asked;
    ASSERT_EQ(resolve(players[0], spell, asked), Response::RespOk) << noticeText(asked).toStdString();
    const Event_PromptRequest request = requestOf(asked);
    ASSERT_FALSE(request.prompt().options().empty());
    ASSERT_EQ(answer(players[0], request, 0), Response::RespOk);
    Server_Card *exiled = findIn(players[0], ZoneNames::EXILE, QStringLiteral("Test Bear"));
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(counterOf(exiled, QStringLiteral("TIME")), 2);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    Server_Card *back = findIn(players[0], ZoneNames::HAND, QStringLiteral("Test Bear"));
    ASSERT_NE(back, nullptr);
    EXPECT_EQ(counterOf(back, QStringLiteral("TIME")), 0);
}

TEST_F(ChangezoneAttachControlTest, ATargetedPermanentIsExiledWithCountersAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[1], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = put(players[0], QStringLiteral("Test Suspend Like"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrowToCard(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    Server_Card *exiled = findIn(players[1], ZoneNames::EXILE, QStringLiteral("Test Bear"));
    ASSERT_NE(exiled, nullptr);
    EXPECT_EQ(counterOf(exiled, QStringLiteral("TIME")), 2);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    Server_Card *restored = findIn(players[1], ZoneNames::TABLE, QStringLiteral("Test Bear"));
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(counterOf(restored, QStringLiteral("TIME")), 0);
}

TEST_F(ChangezoneAttachControlTest, AutomationOffLeavesTheMoveOnTheStack)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], QStringLiteral("Test Exile Self"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespFunctionNotAllowed);
    EXPECT_NE(findIn(players[0], ZoneNames::STACK, QStringLiteral("Test Exile Self")), nullptr);
    EXPECT_EQ(findIn(players[0], ZoneNames::EXILE, QStringLiteral("Test Exile Self")), nullptr);
}

} // namespace

/// Puts the Aura on the stack aimed at @p dead (a graveyard card) and resolves it; returns the Aura's trigger offer.
#define REANIMATE_SETUP(deadPlayer)                                                                                    \
    startGame();                                                                                                       \
    Server_Card *dead = put(deadPlayer, QStringLiteral("Test Bear"), ZoneNames::GRAVE);                                \
    Server_Card *aura = put(players[0], QStringLiteral("Test Reanimate"), ZoneNames::STACK);                           \
    ASSERT_NE(dead, nullptr);                                                                                          \
    ASSERT_NE(aura, nullptr);                                                                                          \
    ASSERT_EQ(arrowToCard(players[0], aura, dead), Response::RespOk);                                                  \
    const int auraId = aura->getId();                                                                                  \
    ASSERT_EQ(resolveAsCommand(players[0], aura), Response::RespOk);                                                   \
    Server_Card *offer = nullptr;                                                                                      \
    for (Server_Card * each : zone(players[0], ZoneNames::STACK)->getCards()) {                                        \
        if (each->isOfferedTrigger()) {                                                                                \
            offer = each;                                                                                              \
        }                                                                                                              \
    }                                                                                                                  \
    ASSERT_NE(offer, nullptr)

TEST_F(ChangezoneAttachControlTest, ReanimateAuraReturnsAnOpponentsCreatureUnderTheAurasControllerAndAttaches)
{
    REANIMATE_SETUP(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    Server_Card *bear = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(bear->getZone()->getPlayer(), players[0]); // the Aura's controller took control
    EXPECT_EQ(findIn(players[1], ZoneNames::GRAVE, QStringLiteral("Test Bear")), nullptr);
    Server_Card *onTable = zone(players[0], ZoneNames::TABLE)->getCard(auraId);
    ASSERT_NE(onTable, nullptr);
    EXPECT_EQ(onTable->getParentCard(), bear);
    EXPECT_EQ(onTable->getEnchantedGraveCardId(), -1);
}

TEST_F(ChangezoneAttachControlTest, ReanimateAuraReturnsTheCasterOwnCreature)
{
    REANIMATE_SETUP(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    Server_Card *bear = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(auraId)->getParentCard(), bear);
}

TEST_F(ChangezoneAttachControlTest, ReanimateAuraDoesNothingWhenTheCardLeftTheGraveyardInResponse)
{
    REANIMATE_SETUP(players[1]);
    CardToMove move;
    move.set_card_id(dead->getId());
    GameEventStorage moveEvents;
    ASSERT_EQ(players[1]->moveCard(moveEvents, zone(players[1], ZoneNames::GRAVE), {&move},
                                   zone(players[1], ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], offer, ges);
    EXPECT_EQ(findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);
    EXPECT_EQ(findIn(players[1], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);
}

TEST_F(ChangezoneAttachControlTest, ReanimateAuraLeavingMakesTheCreaturesControllerSacrificeIt)
{
    REANIMATE_SETUP(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    ASSERT_NE(findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);

    CommandContainer container;
    container.set_game_id(1);
    Command_MoveCard *cmd = container.add_game_command()->MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::TABLE);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(auraId);
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::GRAVE);
    ResponseContainer rc(0);
    GameEventStorage moveEvents;
    ASSERT_EQ(players[0]->processGameCommand(container.game_command(0), rc, moveEvents), Response::RespOk);
    moveEvents.sendToGame(game);
    for (Server_Card *each : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (each->isOfferedTrigger()) {
            GameEventStorage sacrifice;
            ASSERT_EQ(resolve(players[0], each, sacrifice), Response::RespOk);
        }
    }
    EXPECT_EQ(findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), nullptr);
    EXPECT_NE(findIn(players[1], ZoneNames::GRAVE, QStringLiteral("Test Bear")), nullptr);
}

// #4660: the state-based check of a reanimating Aura finds its remembered creature by serial: a stale address hint on
// the delayed trigger's record does not bin an Aura that still enchants it.
TEST_F(ChangezoneAttachControlTest, TheStateBasedActionKeepsAReanimateAuraWhenItsRecordsAddressHintIsStale)
{
    REANIMATE_SETUP(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    Server_Card *bear = findIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    Server_Card *stranger = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    int stale = 0;
    for (const EffectStatic &entry : game->getEffectStatics()) {
        if (entry.remembers && !entry.remembered.isEmpty()) {
            const_cast<EffectStatic &>(entry).remembered.first().card = stranger;
            ++stale;
        }
    }
    ASSERT_GE(stale, 1);
    for (const SbaFinding &finding : computeAdvisorySbas(game, server.library)) {
        EXPECT_FALSE(finding.kind == SbaFinding::UnattachedAura && finding.cardIds.contains(auraId));
    }
}
