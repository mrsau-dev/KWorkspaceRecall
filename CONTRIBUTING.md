# Contributing

Start with the [architecture](docs/Architecture.md) and reproduce the smallest relevant case in [Testing](docs/Testing.md). Keep compositor callbacks bounded. A plugin crash can end a desktop session.

- Use C++20, explicit ownership and one responsibility per component. Keep private KWin types inside the adapter. Do not add application-name placement rules.
- Give every file a purpose and every function, constructor, callback, test, signal and slot a documentation comment. Include inputs, outputs or effects, refusal and error behavior, and thread assumptions. A file or class can state a shared threading rule. Public declarations are the authoritative API documentation for their definitions.
- Document invariants, state transitions and unusual ordering inline. Give timing constants a unit and a reason. Update decision notes alongside policy changes.
- Add synthetic tests independently of the captured layout. Run the build, lint and relevant lab tests. Report skips and wrong placements separately. Preserve failed cases in the test suite.
- Never commit databases, SDKs, generated files, logs, client data or private layouts. Keep commits focused. Do not publish or tag without owner approval.

The project contains original implementation code and links against Qt, KDE Frameworks and KWin. Matching upstream KWin headers are external build inputs. The comparison harness references the separately installed Remember Window Positions script by rxappdev (GPLv3). No script code or third-party binaries are redistributed. A project license has not been selected. Resolve distribution terms before publishing.
