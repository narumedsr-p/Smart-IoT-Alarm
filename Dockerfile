# Zero npm dependencies in this project (server.js and simulate-esp32.js only
# use Node's built-in fetch/http), so no package.json, no npm install.
FROM node:22-alpine
WORKDIR /app
COPY server/ ./server/
COPY dashboard/ ./dashboard/
EXPOSE 8787
CMD ["node", "server/server.js"]
