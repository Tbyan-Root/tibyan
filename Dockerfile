# صورة البلاي جراوند: مترجم تبيان كامل مع gcc، وخادم محرر واحد.
FROM debian:bookworm-slim
RUN apt-get update \
 && apt-get install -y --no-install-recommends gcc libc6-dev make ca-certificates libsqlite3-0 zlib1g-dev \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY . .
RUN make tibyan playground/playground \
 && useradd -m -u 10001 runner \
 && chown -R runner /app
USER runner
ENV PORT=8080
EXPOSE 8080
# --public مع --key-env: لا يعمل الخادم على عنوان عام بلا مفتاح
CMD ["./playground/playground", "--root", ".", "--tibyan", "./tibyan", \
     "--public", "--key-env", "TIBYAN_KEY", "--port-env", "PORT"]
