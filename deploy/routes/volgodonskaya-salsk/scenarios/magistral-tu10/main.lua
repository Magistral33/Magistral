-- Сценарий ТУ10 для маршрута «Волгодонская — Сальск».
--
-- ФАКТИЧЕСКИЙ СТАРТ (сверено с topology/waypoints.conf и траекториями):
-- поезд №6402 (тепловоз ТУ10М-001, конфиг tu10-test) стоит на траектории
-- peregon1_103km-vol_6-n в координате 1150.0 и обращён по ходу +1 к станции
-- Волгодонская. Это подход к входному светофору Н: точка «Волгодонская (Н)»
-- находится на той же траектории в координате 1290 (в 140 м впереди).
-- Маршрут проходит по станции Волгодонская и перегону до станции Саловский,
-- путь 1 (waypoint «Саловский (путь1)», track_sal_p1, координата 967).
-- Точная длина маршрута по топологии от старта до этой точки — 16 118,5 м
-- (см. trip_session.json: target_distance_m = 16118.5).
--
-- Раньше в комментарии ошибочно утверждалось, что тепловоз стоит на пути 1
-- (track_vol_p1, coord 490): это точка старта сценария Train_6813 и другого
-- поезда, а не магистрального ТУ10.

setTime("08:00:00")

train0 = TrainData.new()
train0.name = "6402"
train0.config = "tu10-test"
train0.traj = "peregon1_103km-vol_6-n"
train0.coord = 1150.0
train0.dir = 1
setTrain(train0)

-- Пассажирский состав PV48-051 (три вагона) у платформы на пути 1.
-- Путь 1 и координата 500 соответствуют waypoints.conf; траектория
-- track_vol_p1 не входит в маршрут поезда №6402.
pass_train = TrainData.new()
pass_train.name = "PV48-051"
pass_train.config = "pv48-051-3"
pass_train.traj = "track_vol_p1"
pass_train.coord = 500.0
pass_train.dir = 1
setTrain(pass_train)

-- Живой трафик станции Волгодонская на соседних путях (пути 3 и 4
-- свободны от маршрута поезда №6402, который идёт через путь 2).
freight_loaded = TrainData.new()
freight_loaded.name = "2408"
freight_loaded.config = "vl60k-1737-frLoads"
freight_loaded.traj = "track_vol_p3"
freight_loaded.coord = 380.0
freight_loaded.dir = 1
setTrain(freight_loaded)

shunt_train = TrainData.new()
shunt_train.name = "М-17"
shunt_train.config = "vl60k-1737-frEmpties"
shunt_train.traj = "track_vol_p4"
shunt_train.coord = 520.0
shunt_train.dir = -1
setTrain(shunt_train)

-- Светофоры и стрелки: маршрут от входного светофора Н станции
-- Волгодонская до пути 1 станции Саловский строится только после того,
-- как сервис ДСП выдал разрешение (radio_response.json: "dsp_cleared": true).
-- До разрешения светофоры закрыты, поезд удерживается; показания АЛСН
-- в модуле ТУ10М-001 также зависят от разрешения ДСП и фазы движения.
local function read_radio_response()
    local candidates = {
        "ai/radio_response.json",
        "../ai/radio_response.json",
        "../../deploy/ai/radio_response.json",
        "deploy/ai/radio_response.json",
    }
    for _, path in ipairs(candidates) do
        local f = io.open(path, "r")
        if f then
            local data = f:read("*a")
            f:close()
            return data or ""
        end
    end
    return ""
end

local train_route_built = false
function wait_dsp_clearance()
    if train_route_built then
        return TRIG_DELETE
    end
    local data = read_radio_response()
    if data:match('"dsp_cleared"%s*:%s*true') then
        buildTrainRoute("peregon1_103km-vol_6-n", "track_sal_p1", 1)
        train_route_built = true
        logMessage("ДСП: разрешение получено, маршрут поезда 6402 до Саловского (путь 1) открыт")
        return TRIG_DELETE
    end
    return TRIG_SAFE
end

-- Опрашиваем статус ДСП, пока разрешение не появится (после этого триггер
-- удаляется и файл больше не читается).
closeSignal("vol_Н", 1) -- держим входной светофор Н закрытым до разрешения ДСП
setTrigger(wait_dsp_clearance)
