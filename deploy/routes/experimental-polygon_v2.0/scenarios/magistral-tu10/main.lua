-- Время суток: день, иначе сцена и кабина выглядят «чёрными» (ночь)
setTime("12:00")

train0 = TrainData.new()
train0.name = "0"
train0.config = "tu10-test"
train0.traj = "track_a-b_1-3"
train0.coord = 0
train0.dir = 1
setTrain(train0)

