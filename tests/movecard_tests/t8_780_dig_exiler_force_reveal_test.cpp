/** @file t8_780_dig_exiler_force_reveal_test.cpp
 *  @brief train-t8-780: Dig's ForceReveal$ (who the looked cards are revealed to) and DefinedExiler$ (who is
 *         recorded as having exiled them), and a Defined$ player that wins over the link's target. The scripts are
 *         made-up cards with the lines of real Forge scripts; the real cards are checked when FORGE_CARDSFOLDER is
 *         set.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    // Gonti, Night Minister's trigger chain.
    {"minister",
     "Name:Test Minister\nManaCost:2 B B\nTypes:Legendary Creature Rogue\nPT:3/4\n"
     "T:Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Opponent | CombatDamage$ True | "
     "TriggerZones$ Battlefield | Execute$ TrigDig | TriggerDescription$ x\n"
     "SVar:TrigDig:DB$ Dig | DigNum$ 1 | Defined$ TriggeredTarget | ForceReveal$ TriggeredSourceController | "
     "DefinedExiler$ TriggeredSourceController | ChangeNum$ All | DestinationZone$ Exile | ExileFaceDown$ True | "
     "RememberChanged$ True | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ STPlay | "
     "SubAbility$ DBCleanup | ForgetOnMoved$ Exile | EffectOwner$ TriggeredSourceController | Duration$ Permanent\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:STPlay:Mode$ Continuous | MayLookAt$ You | MayPlay$ True | MayPlayIgnoreType$ True | "
     "Affected$ Card.IsRemembered | AffectedZone$ Exile | Description$ x\n"},
    // Vulcan Mind-Meld.
    {"meld",
     "Name:Test Mind Meld\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ Dig | ValidTgts$ Opponent | Defined$ You | ForceReveal$ Targeted | DefinedExiler$ Targeted | DigNum$ 1 | "
     "ChangeNum$ All | DestinationZone$ Exile | ExileFaceDown$ True | RememberChanged$ True | "
     "SubAbility$ DBEffectOpp\n"
     "SVar:DBEffectOpp:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ STPlay | EffectOwner$ Targeted | "
     "Duration$ Permanent | ForgetOnMoved$ Exile | SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBDigTheirs\n"
     "SVar:DBDigTheirs:DB$ Dig | Defined$ Targeted | ForceRevealToController$ True | DigNum$ 2 | ChangeNum$ All | "
     "DestinationZone$ Exile | ExileFaceDown$ True | RememberChanged$ True | SubAbility$ DBEffectMe\n"
     "SVar:DBEffectMe:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ STPlay | EffectOwner$ You | "
     "Duration$ Permanent | ForgetOnMoved$ Exile | SubAbility$ DBCleanup2\n"
     "SVar:DBCleanup2:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:STPlay:Mode$ Continuous | MayLookAt$ True | MayPlay$ True | MayPlayIgnoreType$ True | "
     "Affected$ Card.IsRemembered | AffectedZone$ Exile | Description$ x\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Minister", "main");
    deck.addCard("Test Mind Meld", "main");
    deck.addCard("Test Ogre", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The private reveals sent to @p recipient.
QList<Event_RevealCards> privateRevealsOf(const GameEventStorage &ges, int recipient)
{
    QList<Event_RevealCards> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_RevealCards::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToPrivate) &&
            item->getPrivatePlayerId() == recipient) {
            result.append(event.GetExtension(Event_RevealCards::ext));
        }
    }
    return result;
}

QList<int> revealedIds(const QList<Event_RevealCards> &reveals)
{
    QList<int> ids;
    for (const Event_RevealCards &reveal : reveals) {
        for (const ServerInfo_Card &card : reveal.cards()) {
            ids.append(card.id());
        }
    }
    return ids;
}

class T8DigExilerTest : public ::testing::Test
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(const Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to, outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards().at(i)->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
                return zone(player, to)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// The cards at the top of @p player's library, top first.
    static QList<Server_Card *> top(const Server_Player *player, int count)
    {
        return zone(player, ZoneNames::DECK)->getCards().mid(0, count);
    }

    static QList<int> ids(const QList<Server_Card *> &cards)
    {
        QList<int> result;
        for (const Server_Card *card : cards) {
            result.append(card->getId());
        }
        return result;
    }

    Response::ResponseCode target(Server_Player *from, const Server_Card *source, const Server_Player *to)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(from->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(source->getId());
        arrow.set_target_player_id(to->getPlayerId());
        GameEventStorage ges;
        return from->cmdCreateArrow(arrow, rc, ges);
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// @p caster moves @p owner's exiled card onto their own stack.
    Response::ResponseCode cast(Server_Player *caster, const Server_Player *owner, const Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(owner->getPlayerId());
        move->set_start_zone(ZoneNames::EXILE);
        move->set_target_player_id(caster->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        GameEventStorage ges;
        const auto response = caster->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    QList<int> permitted(const Server_Player *player)
    {
        QList<int> result;
        for (const auto &p : serverrules::playPermissionsOf(game, server.library, player->getPlayerId())) {
            result.append(p.cardId);
        }
        std::sort(result.begin(), result.end());
        return result;
    }

    static QList<int> sorted(QList<int> list)
    {
        std::sort(list.begin(), list.end());
        return list;
    }

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    /// Player 0's @p attacker deals unblocked combat damage to @p defender; returns the offered triggers of @p host.
    QList<Server_Card *> combatDamage(Server_Card *attacker, Server_Player *defender, Server_Player *host)
    {
        game->setActivePhase(kDeclareAttackers);
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(defender->getPlayerId());
        declare.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(defender->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        Command_DealCombatDamage deal;
        GameEventStorage damage;
        EXPECT_EQ(players[0]->cmdDealCombatDamage(deal, rc, damage), Response::RespOk);
        damage.sendToGame(game);
        QList<Server_Card *> offers;
        for (Server_Card *card : zone(host, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                offers.append(card);
            }
        }
        return offers;
    }
};

TEST_F(T8DigExilerTest, MindMeldExilesTheCastersOwnTopCardAndShowsItToTheTargetedOpponent)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *foe = players[2];
    Server_Card *spell = place(me, "Test Mind Meld", ZoneNames::STACK);
    ASSERT_EQ(target(me, spell, foe), Response::RespOk);
    const QList<Server_Card *> mine = top(me, 1);
    const QList<Server_Card *> theirs = top(foe, 2);
    const QList<int> myLibrary = ids(zone(me, ZoneNames::DECK)->getCards());
    const QList<int> theirLibrary = ids(zone(foe, ZoneNames::DECK)->getCards());
    const QList<int> otherLibrary = ids(zone(players[1], ZoneNames::DECK)->getCards());
    const QList<int> mineId = ids(mine);
    const QList<int> theirIds = ids(theirs);

    GameEventStorage ges;
    ASSERT_EQ(resolve(me, spell, ges), Response::RespOk);

    // Defined$ You: the caster's library, not the targeted opponent's.
    Server_CardZone *myExile = zone(me, ZoneNames::EXILE);
    Server_CardZone *theirExile = zone(foe, ZoneNames::EXILE);
    ASSERT_EQ(myExile->getCards().size(), 1);
    ASSERT_EQ(theirExile->getCards().size(), 2);
    EXPECT_EQ(myExile->getCards().first(), mine.first());
    EXPECT_TRUE(mine.first()->getFaceDown());
    EXPECT_EQ(ids(zone(players[1], ZoneNames::DECK)->getCards()), otherLibrary);

    // ForceReveal$ Targeted: the opponent sees it, the caster does not; ForceRevealToController$ for theirs.
    EXPECT_EQ(revealedIds(privateRevealsOf(ges, foe->getPlayerId())), mineId);
    EXPECT_EQ(revealedIds(privateRevealsOf(ges, me->getPlayerId())), theirIds);
    EXPECT_TRUE(privateRevealsOf(ges, players[1]->getPlayerId()).isEmpty());

    // DefinedExiler$ Targeted: the opponent exiled the caster's card; the caster exiled theirs.
    EXPECT_EQ(mine.first()->getExiledByPlayerId(), foe->getPlayerId());
    for (const Server_Card *card : theirs) {
        EXPECT_EQ(card->getExiledByPlayerId(), me->getPlayerId());
    }

    // Each may play what they were given.
    EXPECT_EQ(permitted(foe), ids({mine.first()}));
    EXPECT_EQ(permitted(me), sorted(ids(theirExile->getCards())));
    EXPECT_TRUE(mine.first()->mayLookFaceDown(foe->getPlayerId()));
    EXPECT_FALSE(mine.first()->mayLookFaceDown(me->getPlayerId()));

    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_EQ(ids(zone(me, ZoneNames::DECK)->getCards()), myLibrary);
    EXPECT_EQ(ids(zone(foe, ZoneNames::DECK)->getCards()), theirLibrary);
    EXPECT_TRUE(myExile->getCards().isEmpty());
    EXPECT_TRUE(theirExile->getCards().isEmpty());
    EXPECT_TRUE(permitted(me).isEmpty());
    EXPECT_TRUE(permitted(foe).isEmpty());
    for (const Server_Card *card : zone(me, ZoneNames::DECK)->getCards()) {
        EXPECT_EQ(card->getExiledByPlayerId(), -1);
        EXPECT_FALSE(card->mayLookFaceDown(foe->getPlayerId()));
    }
}

TEST_F(T8DigExilerTest, MindMeldsOpponentCastsTheCastersExiledCard)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Mind Meld", ZoneNames::STACK);
    ASSERT_EQ(target(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    const Server_Card *exiled = zone(players[0], ZoneNames::EXILE)->getCards().first();
    // Its controller's main phase: the exiled card may be a creature or a land.
    game->setActivePlayer(players[1]->getPlayerId());
    game->setActivePhase(3);
    EXPECT_NE(cast(players[2], players[0], exiled), Response::RespOk);
    EXPECT_EQ(cast(players[1], players[0], exiled), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 1);
    Server_Card *cardSpell = zone(players[1], ZoneNames::STACK)->getCards().first();
    EXPECT_FALSE(cardSpell->getFaceDown());

    // Taking the cast back leaves the card exiled face down, still theirs to cast.
    GameCommand back;
    auto *move = back.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(players[1]->getPlayerId());
    move->set_start_zone(ZoneNames::STACK);
    move->set_target_player_id(players[0]->getPlayerId());
    move->set_target_zone(ZoneNames::EXILE);
    move->set_x(0);
    move->set_y(0);
    move->mutable_cards_to_move()->add_card()->set_card_id(cardSpell->getId());
    GameEventStorage backEvents;
    ASSERT_EQ(players[1]->processGameCommand(back, rc, backEvents), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    Server_Card *returned = zone(players[0], ZoneNames::EXILE)->getCards().first();
    EXPECT_TRUE(returned->getFaceDown());
    EXPECT_EQ(permitted(players[1]), ids({returned}));
}

TEST_F(T8DigExilerTest, MinisterGivesTheCardToTheDamagingCreaturesController)
{
    startGame();
    Server_Player *attacker = players[0];
    Server_Player *defender = players[1];
    Server_Player *host = players[2]; // Gonti's controller is not the damaging creature's controller
    place(host, "Test Minister", ZoneNames::TABLE);
    Server_Card *ogre = place(attacker, "Test Ogre", ZoneNames::TABLE);
    ogre->setPT("4/4");
    const QList<Server_Card *> offers = combatDamage(ogre, defender, host);
    ASSERT_EQ(offers.size(), 1);
    const QList<Server_Card *> seen = top(defender, 1);
    const QList<int> library = ids(zone(defender, ZoneNames::DECK)->getCards());
    const QList<int> seenId = ids(seen);

    GameEventStorage ges;
    ASSERT_EQ(resolve(host, offers.first(), ges), Response::RespOk);

    Server_CardZone *exile = zone(defender, ZoneNames::EXILE);
    ASSERT_EQ(exile->getCards().size(), 1);
    EXPECT_EQ(exile->getCards().first(), seen.first());
    EXPECT_TRUE(seen.first()->getFaceDown());
    EXPECT_EQ(revealedIds(privateRevealsOf(ges, attacker->getPlayerId())), seenId);
    EXPECT_TRUE(privateRevealsOf(ges, host->getPlayerId()).isEmpty());
    EXPECT_TRUE(privateRevealsOf(ges, defender->getPlayerId()).isEmpty());
    EXPECT_EQ(seen.first()->getExiledByPlayerId(), attacker->getPlayerId());
    EXPECT_EQ(permitted(attacker), ids({seen.first()}));
    EXPECT_TRUE(permitted(host).isEmpty());
    EXPECT_TRUE(seen.first()->mayLookFaceDown(attacker->getPlayerId()));
    EXPECT_FALSE(seen.first()->mayLookFaceDown(host->getPlayerId()));

    ASSERT_EQ(undoResolve(host), Response::RespOk);
    EXPECT_EQ(ids(zone(defender, ZoneNames::DECK)->getCards()), library);
    EXPECT_TRUE(exile->getCards().isEmpty());
    EXPECT_TRUE(permitted(attacker).isEmpty());
    EXPECT_EQ(zone(defender, ZoneNames::DECK)->getCards().first()->getExiledByPlayerId(), -1);
}

// ---- the support check ----

QStringList check(const char *line)
{
    const QMap<QString, QString> svars;
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)), false, &svars);
}

TEST(T8DigExilerSupportTest, PlayerWordsTheServerResolvesAreAccepted)
{
    EXPECT_EQ(check("SP$ Dig | ValidTgts$ Opponent | Defined$ You | ForceReveal$ Targeted | DefinedExiler$ Targeted | "
                    "DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | ExileFaceDown$ True"),
              QStringList{});
    EXPECT_EQ(check("DB$ Dig | DigNum$ 1 | Defined$ You | ForceReveal$ TriggeredSourceController | "
                    "DefinedExiler$ TriggeredSourceController | ChangeNum$ All | DestinationZone$ Exile"),
              QStringList{});
}

TEST(T8DigExilerSupportTest, OtherFormsStayRefused)
{
    EXPECT_TRUE(check("DB$ Dig | DigNum$ 1 | ForceReveal$ Player").contains(QStringLiteral("param:Dig.ForceReveal")));
    EXPECT_TRUE(check("DB$ Dig | DigNum$ 1 | DefinedExiler$ ReplacedPlayer | DestinationZone$ Exile")
                    .contains(QStringLiteral("param:Dig.DefinedExiler")));
    // Nothing is exiled, so there is no exiler to record.
    EXPECT_TRUE(check("DB$ Dig | DigNum$ 2 | DefinedExiler$ You | DestinationZone$ Hand")
                    .contains(QStringLiteral("param:Dig.DefinedExiler")));
}

TEST(T8DigExilerSupportTest, TheRealCardsAreFullySupported)
{
    QString root = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
    if (root.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *path : {"g/gonti_night_minister", "v/vulcan_mind_meld"}) {
        QFile file(QStringLiteral("%1/%2.txt").arg(root, QString::fromLatin1(path)));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        const rules::FaceSupport support =
            rules::checkSupport(rules::CardScript::parse(QString::fromUtf8(file.readAll())).faces.value(0));
        QStringList reasons = support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            reasons += ability.reasons;
        }
        EXPECT_EQ(reasons, QStringList{}) << path;
    }
}

} // namespace
