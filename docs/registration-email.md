# Registration and password-reset e-mail

Servatrice sends activation and password-reset codes with its own SMTP client (`[smtp]` in `servatrice.ini`).
For commander.tasogare.moe it sends through Google Workspace, from a dedicated account,
`autotriceregistration@tasogare.moe`. Its password never goes in git.

## One-time setup

### 1. Sending account (Google Workspace admin)

1. Admin console → Directory → Users → Add new user: `autotriceregistration@tasogare.moe`.
2. Sign in as that user once. Turn on 2-Step Verification (Google Account → Security).
3. Still signed in as that user: Google Account → Security → App passwords. Create one named `autotrice`.
   Google shows it once, as 16 letters; it goes into the server config in step 3.
   If "App passwords" is missing, allow it for the organisation: Admin console → Security → Authentication →
   2-step verification, and make sure the user isn't in a "security key only" policy.

Gmail lets one account send about 2,000 messages a day, far more than registrations need.

### 2. DNS (Cloudflare, zone tasogare.moe)

SPF (`v=spf1 include:_spf.google.com ~all`) and Google DKIM (`google._domainkey`) are already in place. Add DMARC:

| Type | Name     | Content                                                   |
| ---- | -------- | --------------------------------------------------------- |
| TXT  | `_dmarc` | `v=DMARC1; p=none; rua=mailto:digitalily@tasogare.moe`    |

`p=none` only reports. Tighten it to `p=quarantine` once the reports show only Google sending for the domain.

### 3. Server config (on the host, not in git)

In the `servatrice.ini` the live container reads, set the `[smtp]` section:

```ini
[smtp]
enableinternalsmtpclient=true
connection=tcp
host=smtp.gmail.com
port=587
username=autotriceregistration@tasogare.moe
password=THE_APP_PASSWORD
email=autotriceregistration@tasogare.moe
name="Autotrice"
```

`connection=tcp` on port 587 upgrades to TLS (STARTTLS) on its own. Copy `subject` and `body` from
`servatrice/servatrice.ini.example`, along with `[forgotpassword]` `subject`/`body`. Then make the file readable
only by its owner: `chmod 600 servatrice.ini`.

Sending only starts when the server has something to send:
- activation codes when `registration/requireemailactivation=true` (the default);
- reset codes when `forgotpassword/enable=true`.

Email and email activation are required to register by default, so a server that leaves those keys unset
sends activation codes as soon as this config is in place. Set `registration/requireemail=false` and
`registration/requireemailactivation=false` to allow sign-ups without an email.

### 4. Test on staging first

1. Register a test account with a Gmail address and with an Outlook address.
2. Each activation e-mail should reach the inbox (not spam) within a minute or two, from "Autotrice".
3. In Gmail, "Show original" should show `SPF: PASS`, `DKIM: PASS` and `DMARC: PASS`.
4. Enter the code in Activate Account and log in.
5. The servatrice log shows each send and any SMTP error (for example a wrong app password).

## Rotating the password

Make a new app password on the sending account and delete the old one, put the new one in `servatrice.ini`, and
restart servatrice.
