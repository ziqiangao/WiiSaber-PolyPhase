---@class ListViewWidget
BeatSaverSearch = {}

function BeatSaverSearch:Create()
end

function BeatSaverSearch:Awake()
    Http.Get("https://api.beatsaver.com/maps/latest?pageSize=8",ListCallback)
end

---@param r HttpResponse
function ListCallback(r)
    Log.Debug("Got HttpResponse")
    if r:IsSuccess() then
        local json = r:GetJson()

        for index, value in ipairs(json) do
            
        end
    end
end

function ImageCallback()
    
end

function BeatSaverSearch:Tick(deltaTime)
end

