LogoFlicker = {
    Ticks = 0,
    Moment = 0
}

function LogoFlicker:Create()
    Ticks = 0
    Moment = math.random()*2 + 1
end

function LogoFlicker:Tick(deltaTime)
    Ticks = Ticks + deltaTime
    if Ticks > Moment then
        if Ticks > Moment + .2 then
            Ticks = 0
            Moment = math.random()*2 + 1
            self:SetColor(Vec(1,1,1,1))
        else
            self:SetColor(Vec(1,1,1,math.random()*.4+.6))
        end
    end
end