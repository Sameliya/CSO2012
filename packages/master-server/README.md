# 主控服务

`main.ts` 组合 Bun HTTP 应用、监听器和本机流程。查询 HTTP 状态可先区分主控、注册和大厅的就绪情况，再进入对应的连接或持久化代码。[main.ts](src/main.ts)、[本机服务与故障定位](../../docs/maintainers/runtime.md)

| 现象 | 从哪里追踪 |
| --- | --- |
| 注册、认证或重复登录行为异常 | HTTP 注册路由、账号校验和本地 JSON 会话。[main.ts](src/main.ts)、[accounts.ts](src/accounts.ts)、[gateway.ts](src/gateway.ts)、[lobby.ts](src/lobby.ts) |
| UI 找不到频道、房间或玩家 | TCP 监听器先解帧，二进制大厅再交给房间状态和目录编码。[listener2012.ts](src/listener2012.ts)、[binary-lobby.ts](src/binary-lobby.ts)、[rooms.ts](src/rooms.ts)、[rooms2012.ts](src/rooms2012.ts) |
| 准备成功后无法开局或原座位丢失 | 检查当前成员、租期、宿主接管和结束时的释放。[local-play.ts](src/local-play.ts)、[registered-room.ts](src/registered-room.ts)、[native-preparation.ts](src/native-preparation.ts) |
| 奖励、库存或活动配装在重登后异常 | 检查结算、账本、库存快照和租期过滤。[economy.ts](src/economy.ts)、[battle-economy.ts](src/battle-economy.ts)、[loadouts.ts](src/loadouts.ts)、[profile2012.ts](src/profile2012.ts) |

## 协议与数据库约束

- 保持外层帧与应用消息的边界、连接内序号、字段宽度和 CP936 文本编码。改目录、资料或回执格式时，同时运行接收方和发送方的用例。[帧测试](test/framing.test.ts)、[协议测试](test/protocol2012.test.ts)、[资料测试](test/profile2012.test.ts)
- 开局和回房以当前房间、原始成员、席位及宿主阶段为准。异步准备失败、超时、取消或离场都应释放所占资源，并防止过期回调提交新状态。[房间测试](test/rooms.test.ts)、[账号房测试](test/registered-room.test.ts)
- 奖励以已核验的完局与座位为依据。购买、抽取、奖励和对应的回执与账本在各自事务内提交。同一操作重试应重用兼容回执，冲突的请求由服务端拒绝。[经济事务](src/economy.ts)、[双人账本](src/battle-economy.ts)
- 数据库启动会串行执行已登记的迁移并核对已应用版本的摘要。扩展表结构时追加编号迁移并登记到执行器，同时检查便携账号服的文件清单。[迁移执行器](src/database.ts)、[便携账号服打包脚本](../../scripts/battle-server-pack.ps1)

## 验证

从项目根运行 `bun test packages/master-server/test`。测试使用合成状态、回环连接和数据库替身。需要真实事务或同版资源的预检使用独立目录和临时 PostgreSQL。[测试指南](../../docs/testing.md)
