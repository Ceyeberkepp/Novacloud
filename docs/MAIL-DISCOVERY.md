# Cyverax smart mail discovery (reusable foundation)

This package is intentionally not wired to NovaCloud’s preview notification controls. `server/mail-discovery.mjs` provides the shared first-party SMTP/IMAP discovery contract. The existing Settings → Organization → Alerting Integrations checkbox is a local UI demonstration, not a persisted or functional mail transport. No delivery is configured, no mail is sent, and no credentials are requested or used by this package.

When real notification configuration exists, an explicitly authorized operator action may pass only the mailbox domain to `discoverMailSettings`. Present all returned candidates as advisory proposals and require explicit review and validation before saving. Never forward a password to a newly discovered host, skip certificate verification, infer a submission server from MX, or claim DNS evidence establishes server ownership, authentication compatibility or reachability. Apply the product’s endpoint security policies and retain existing settings if discovery fails. For mailbox integrations, authentication may require OAuth; use the supported provider flow rather than treating warnings as successful setup.

Run the isolated tests with `node --test test/mail-discovery.test.mjs`; they inject DNS fixtures and do not contact any server.
