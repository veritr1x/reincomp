"""Read the real Archive home page through its ASGI application during startup."""
from __future__ import annotations

import asyncio
from pathlib import Path


async def warm_archive(database: Path, app, port: int, token: str) -> int | None:
    """Populate Archive's normal caches once. Never follow a redirect to index setup."""
    if not database.is_file():
        return None
    host = b"127.0.0.1:" + str(port).encode("ascii")
    scope = {
        "type": "http", "http_version": "1.1", "scheme": "http", "method": "GET",
        "asgi": {"version": "3.0", "spec_version": "2.4"},
        "server": ("127.0.0.1", port), "client": ("127.0.0.1", 0),
        "root_path": "", "path": "/", "raw_path": b"/", "query_string": b"",
        "headers": [(b"host", host), (b"cookie", b"lunar_archive=" + token.encode("ascii"))],
    }
    requested = False
    closed = asyncio.Event()
    status = None

    async def receive():
        nonlocal requested
        if not requested:
            requested = True
            return {"type": "http.request", "body": b"", "more_body": False}
        await closed.wait()
        return {"type": "http.disconnect"}

    async def discard(message):
        nonlocal status
        if message["type"] == "http.response.start":
            status = message["status"]
        elif message["type"] == "http.response.body" and not message.get("more_body"):
            closed.set()

    await app(scope, receive, discard)
    return status
