# CineTOS server - (c) 2026-2027 Atarinside.com - GNU GPL v2 or later
FROM debian:12-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends gcc libc6-dev
COPY encoder /encoder
RUN gcc -O3 -o /encoder/encoder /encoder/encoder.c -lm

FROM debian:12-slim
RUN apt-get update && apt-get install -y --no-install-recommends python3 ffmpeg && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY --from=build /encoder/encoder /app/encoder/encoder
COPY cinetos /app/cinetos
RUN mkdir /cache && chown 99:100 /cache
ENV PYTHONUNBUFFERED=1 PYTHONDONTWRITEBYTECODE=1
EXPOSE 8321
HEALTHCHECK --interval=60s --timeout=5s CMD python3 -c "import os,urllib.request as u; u.urlopen('http://127.0.0.1:%s/' % (os.environ.get('PORT') or 8321), timeout=4)"
# nobody:users on Unraid. The films only have to be readable by everybody
USER 99:100
CMD ["python3", "-m", "cinetos"]
