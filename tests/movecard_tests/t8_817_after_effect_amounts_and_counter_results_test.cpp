/** @file t8_817_after_effect_amounts_and_counter_results_test.cpp
 *  @brief T8-817: cards whose later link reads what an earlier link did (damage, token, dig, charm).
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

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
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
const char *kChandra =
    "Name:Chandra, Fire of Kaladesh\n"
    "ManaCost:1 R R\n"
    "Types:Legendary Creature Human Shaman\n"
    "PT:2/2\n"
    "T:Mode$ SpellCast | ValidCard$ Card.Red | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ "
    "TrigUntap | TriggerDescription$ Whenever you cast a red spell, untap CARDNAME.\n"
    "SVar:TrigUntap:DB$ Untap | Defined$ Self\n"
    "A:AB$ DealDamage | Cost$ T | ValidTgts$ Player,Planeswalker | TgtPrompt$ Select target player or planeswalker | "
    "NumDmg$ 1 | SubAbility$ DBTransform | AILogic$ PingAfterAttack | SpellDescription$ CARDNAME deals 1 damage to "
    "target player or planeswalker. If NICKNAME has dealt 3 or more damage this turn, exile her, then return her to "
    "the battlefield transformed under her owner's control.\n"
    "SVar:DBTransform:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | SubAbility$ "
    "DBReturn | ConditionCheckSVar$ X | ConditionSVarCompare$ GE3 | StackDescription$ If CARDNAME has dealt 3 or more "
    "damage this turn, exile her, then return her to the battlefield transformed under her owner's control.\n"
    "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | Transformed$ True "
    "| SubAbility$ DBCleanup | StackDescription$ None\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$TotalDamageDoneByThisTurn\n";

const char *kInferno =
    "Name:Impossible Inferno\n"
    "ManaCost:4 R\n"
    "Types:Instant\n"
    "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 6 | SubAbility$ DBDig | SpellDescription$ CARDNAME deals 6 "
    "damage to target creature. Delirium — If there are four or more card types among cards in your graveyard, exile "
    "the top card of your library. You may play it until the end of your next turn.\n"
    "SVar:DBDig:DB$ Dig | Condition$ Delirium | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
    "RememberChanged$ True | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ STPlay | SubAbility$ DBCleanup | "
    "ForgetOnMoved$ Exile | Duration$ UntilTheEndOfYourNextTurn\n"
    "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | Description$ "
    "You may play it until the end of your next turn.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kIronMan =
    "Name:Iron Man, Titan of Innovation\n"
    "ManaCost:3 U R\n"
    "Types:Legendary Artifact Creature Human Hero\n"
    "PT:4/4\n"
    "K:Flying\n"
    "K:Haste\n"
    "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigToken | TriggerDescription$ Genius Industrialist — Whenever "
    "NICKNAME attacks, create a Treasure token, then you may sacrifice a noncreature artifact. If you do, search your "
    "library for an artifact card with mana value equal to 1 plus the sacrificed artifact's mana value, put it onto "
    "the battlefield tapped, then shuffle.\n"
    "SVar:TrigToken:DB$ Token | TokenScript$ c_a_treasure_sac | TokenOwner$ You | SubAbility$ DBSacrifice\n"
    "SVar:DBSacrifice:DB$ Sacrifice | SacValid$ Artifact.nonCreature | SacMessage$ noncreature artifact | Optional$ "
    "True | RememberSacrificed$ True | SubAbility$ DBChangeZone\n"
    "SVar:DBChangeZone:DB$ ChangeZone | ConditionDefined$ Remembered | ConditionPresent$ Card | Origin$ Library | "
    "Destination$ Battlefield | ChangeType$ Artifact.cmcEQX | ChangeTypeDesc$ artifact card with mana value equal to 1 "
    "plus the sacrificed artifact's mana value | ChangeNum$ 1 | Tapped$ True | AILogic$ SacAndUpgrade | SubAbility$ "
    "DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Remembered$CardManaCost/Plus.1\n"
    "SVar:AIPreference:SacCost$Artifact\n";

const char *kSzat =
    "Name:Szat's Will\n"
    "ManaCost:4 B\n"
    "Types:Instant\n"
    "A:SP$ Charm | MinCharmNum$ 1 | CharmNum$ Count$Compare Y GE1.2.1 | Choices$ DBOppSac,DBExile | "
    "AdditionalDescription$ . If you control a commander as you cast this spell, you may choose both.\n"
    "SVar:DBOppSac:DB$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBChooseCard | SubAbility$ "
    "DBSac | SpellDescription$ Each opponent sacrifices a creature they control with the greatest power.\n"
    "SVar:DBChooseCard:DB$ ChooseCard | Defined$ Player.IsRemembered | Choices$ "
    "Creature.greatestPowerControlledByRemembered | ChoiceTitle$ Choose a creature you control with the greatest power "
    "| Mandatory$ True | Reveal$ True | RememberChosen$ True\n"
    "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Card.IsRemembered | SubAbility$ DBCleanup | StackDescription$ None\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearChosenCard$ True\n"
    "SVar:DBExile:DB$ ChangeZoneAll | ChangeType$ Card.OppCtrl | Origin$ Graveyard | Destination$ Exile | "
    "RememberChanged$ True | SubAbility$ DBToken | SpellDescription$ Exile all cards from all opponents' graveyards, "
    "then create X 0/1 black Thrull creature tokens, where X is the greatest power among creature cards exiled this "
    "way.\n"
    "SVar:DBToken:DB$ Token | TokenScript$ b_0_1_thrull | TokenAmount$ Z | SubAbility$ DBCleanup\n"
    "SVar:Y:Count$Valid Card.IsCommander+YouCtrl\n"
    "SVar:Z:Count$ValidExile Creature.IsRemembered$GreatestCardPower\n";

const char *kTriple =
    "Name:Triple Triad\n"
    "ManaCost:3 R R R\n"
    "Types:Enchantment\n"
    "T:Mode$ Phase | Phase$ Upkeep | TriggerZones$ Battlefield | ValidPlayer$ You | Execute$ TrigExile | "
    "TriggerDescription$ At the beginning of your upkeep, each player exiles the top card of their library. Until end "
    "of turn, you may play the card you own exiled this way and each other card exiled this way with lesser mana value "
    "than it without paying their mana costs.\n"
    "SVar:TrigExile:DB$ Dig | Defined$ Player | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ "
    "True | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | SetChosenNumber$ "
    "Count$ValidExile Card.YouOwn+IsRemembered$CardManaCost | SubAbility$ DBCleanup | ForgetOnMoved$ Exile\n"
    "SVar:Play:Mode$ Continuous | MayPlay$ True | EffectZone$ Command | Affected$ "
    "Card.IsRemembered+YouOwn,Card.IsRemembered+cmcLTX | AffectedZone$ Exile | MayPlayWithoutManaCost$ True | "
    "Description$ Until end of turn, you may play the card you own exiled this way and each other card exiled this way "
    "with lesser mana value than it without paying their mana costs.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$ChosenNumber\n";

const char *kStensia =
    "Name:Stensia Uprising\n"
    "ManaCost:2 R R\n"
    "Types:Enchantment\n"
    "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken | "
    "TriggerDescription$ At the beginning of your end step, create a 1/1 red Human creature token. Then if you control "
    "exactly thirteen permanents, you may sacrifice CARDNAME. When you do, it deals 7 damage to any target.\n"
    "SVar:TrigToken:DB$ Token | TokenScript$ r_1_1_human | SubAbility$ DBSacrifice\n"
    "SVar:DBSacrifice:DB$ Sacrifice | ConditionPresent$ Permanent.YouCtrl | ConditionCompare$ EQ13 | SacValid$ Self | "
    "Optional$ True | RememberSacrificed$ True | SubAbility$ DBImmediateTrig\n"
    "SVar:DBImmediateTrig:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | Execute$ "
    "TrigDamage | SubAbility$ DBCleanup | TriggerDescription$ When you sacrifice CARDNAME, it deals 7 damage to any "
    "target.\n"
    "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 7\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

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

// Triple Triad's own Dig and Effect links (kTriple), on a sorcery instead of an upkeep trigger.
const char *kScripts[][2] = {
    {"triad", "Name:Test Triad\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ Dig | Defined$ Player | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ "
              "True | SubAbility$ DBEffect\n"
              "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | SetChosenNumber$ "
              "Count$ValidExile Card.YouOwn+IsRemembered$CardManaCost | SubAbility$ DBCleanup | ForgetOnMoved$ Exile\n"
              "SVar:Play:Mode$ Continuous | MayPlay$ True | EffectZone$ Command | Affected$ "
              "Card.IsRemembered+YouOwn,Card.IsRemembered+cmcLTX | AffectedZone$ Exile | MayPlayWithoutManaCost$ "
              "True | Description$ x\n"
              "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
              "SVar:X:Count$ChosenNumber\n"},
    {"one", "Name:Test One\nManaCost:1\nTypes:Artifact\n"},
    {"three", "Name:Test Three\nManaCost:3\nTypes:Artifact\n"},
    {"five", "Name:Test Five\nManaCost:5\nTypes:Artifact\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Triad", "Test One", "Test Three", "Test Five"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 16; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kPlayers = 3;

class TripleTriadGameTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kPlayers];
    QuietUserInterface *uis[kPlayers] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kPlayers] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < kPlayers; ++i) {
            users[i].set_name(std::string("Player") + char('A' + i));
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
                          .maxPlayers = kPlayers,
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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < kPlayers; ++i) {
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
        GameCommand phase;
        phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(3);
        ASSERT_EQ(send(active(), phase), Response::RespOk);
    }

    Server_Player *active() const
    {
        for (Server_Player *player : players) {
            if (player->getPlayerId() == game->getActivePlayer()) {
                return player;
            }
        }
        return players[0];
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const auto response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static Server_CardZone *zone(const Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name of @p player's library to @p to (the top of the library for the deck).
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            Server_Card *card = deck->getCards().at(i);
            if (card->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts the card called @p name on top of @p player's library.
    static Server_Card *putOnTop(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
        return card;
    }

    QList<int> permitted(const Server_Player *player)
    {
        QList<int> ids;
        for (const auto &p : serverrules::playPermissionsOf(game, server.library, player->getPlayerId())) {
            ids.append(p.cardId);
        }
        return ids;
    }
};

QStringList reasonsOf(const char *script)
{
    QStringList all;
    for (const rules::CardFace &face : rules::CardScript::parse(QString::fromUtf8(script)).faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    all.removeDuplicates();
    return all;
}
} // namespace

// Triple Triad: a Dig exiles each player's top card, then an Effect stamps the count of the cards it exiled. The Effect
// is the last link before the Cleanup, so the resolver's pausableChain runs it once the cards are in exile.
TEST(T8817AfterEffect, TripleTriadIsSupported)
{
    EXPECT_EQ(reasonsOf(kTriple).join(',').toStdString(), "");
}

// A non-plain link stays refused when something other than a Cleanup follows it (the resolver would not pause there).
TEST(T8817AfterEffect, ANonPlainCountingLinkWithALinkAfterItStaysManual)
{
    const char *script =
        "Name:Test Dig Effect\nManaCost:R\nTypes:Enchantment\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigExile | "
        "TriggerDescription$ x\n"
        "SVar:TrigExile:DB$ Dig | Defined$ Player | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
        "RememberChanged$ True | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | "
        "SetChosenNumber$ Count$ValidExile Card.YouOwn+IsRemembered$CardManaCost | SubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:Play:Mode$ Continuous | MayPlay$ True | EffectZone$ Command | Affected$ Card.IsRemembered+YouOwn | "
        "AffectedZone$ Exile | Description$ x\n";
    EXPECT_TRUE(reasonsOf(script).join(',').contains(QStringLiteral("amount:after-dig")))
        << reasonsOf(script).join(',').toStdString();
}

// The other cards of this slice stay refused with the reason they raise today.
TEST(T8817AfterEffect, TheRestStayManual)
{
    EXPECT_EQ(reasonsOf(kChandra).join(',').toStdString(), "condition:after-dealdamage");
    EXPECT_EQ(reasonsOf(kInferno).join(',').toStdString(), "condition:after-dealdamage");
    EXPECT_EQ(reasonsOf(kIronMan).join(',').toStdString(), "prompt:after-token");
    EXPECT_EQ(reasonsOf(kSzat).join(',').toStdString(), "amount:after-charm");
    EXPECT_EQ(reasonsOf(kStensia).join(',').toStdString(), "condition:after-token,prompt:after-token");
}

// The cards are in exile before the Effect counts: the caster owns a mana value 3 card, one opponent a 1 and the other
// a 5. The caster may play their own and the lesser one, not the greater one.
TEST_F(TripleTriadGameTest, TheEffectCountsTheCardsTheDigExiledAndGrantsTheLesserOnes)
{
    startGame();
    Server_Player *caster = active();
    QList<Server_Player *> others;
    for (Server_Player *player : players) {
        if (player != caster) {
            others.append(player);
        }
    }
    Server_Card *own = putOnTop(caster, "Test Three");
    Server_Card *lesser = putOnTop(others[0], "Test One");
    Server_Card *greater = putOnTop(others[1], "Test Five");
    Server_Card *triad = place(caster, "Test Triad", ZoneNames::STACK);

    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(triad->getId());
    ASSERT_EQ(send(caster, command), Response::RespOk);

    EXPECT_EQ(own->getZone(), zone(caster, ZoneNames::EXILE));
    EXPECT_EQ(lesser->getZone(), zone(others[0], ZoneNames::EXILE));
    EXPECT_EQ(greater->getZone(), zone(others[1], ZoneNames::EXILE));
    const QList<int> mine = permitted(caster);
    EXPECT_TRUE(mine.contains(own->getId())) << "the caster's own exiled card";
    EXPECT_EQ(mine.size(), 2) << "the own card and the one of lesser mana value, not the greater one";
    EXPECT_TRUE(permitted(others[0]).isEmpty());
    EXPECT_TRUE(permitted(others[1]).isEmpty());
}

// A malformed chain of Cleanup links that loops back on itself is refused, not walked forever.
TEST(T8817AfterEffect, ACyclicCleanupChainAfterACountingLinkStaysManual)
{
    const char *script =
        "Name:Test Cycle\nManaCost:R\nTypes:Enchantment\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigExile | "
        "TriggerDescription$ x\n"
        "SVar:TrigExile:DB$ Dig | Defined$ Player | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
        "RememberChanged$ True | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | "
        "SetChosenNumber$ Count$ValidExile Card.YouOwn+IsRemembered$CardManaCost | SubAbility$ DBCleanA\n"
        "SVar:DBCleanA:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBCleanB\n"
        "SVar:DBCleanB:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBCleanA\n"
        "SVar:Play:Mode$ Continuous | MayPlay$ True | EffectZone$ Command | Affected$ Card.IsRemembered+YouOwn | "
        "AffectedZone$ Exile | Description$ x\n";
    EXPECT_TRUE(reasonsOf(script).join(',').contains(QStringLiteral("amount:after-dig")))
        << reasonsOf(script).join(',').toStdString();
}
